// lsmStorageInner.cpp

#include "lsmStorageEngine/lsmStorageInner.h"

#include "common/bytes.h"
#include "sst/sst.h"
#include "sst/sstIterator.h"

#include <stdexcept>
#include <utility>

LsmStorageInner::LsmStorageInner(std::filesystem::path path, LsmStorageOptions options)
    : state_(std::make_shared<const LsmStorageState>(LsmStorageState::create(options))),
      path_(std::move(path)), options_(options),
      block_cache_(std::make_shared<BlockCache>(options_.block_cache_capacity)) {}

std::shared_ptr<LsmStorageInner> LsmStorageInner::open(const std::filesystem::path& path,
                                                       LsmStorageOptions options) {
    return std::make_shared<LsmStorageInner>(path, options);
}

std::shared_ptr<BlockCache> LsmStorageInner::blockCache() const noexcept {
    return block_cache_;
}

void LsmStorageInner::addL0Sstable(std::shared_ptr<const SSTable> table) {
    if (!table) {
        throw std::invalid_argument("SSTable must not be null");
    }
    std::unique_lock<std::mutex> stateLock(state_lock_);
    std::unique_lock<std::shared_mutex> writeGuard(state_rwlock_);
    const uint32_t sstId = table->sstId();
    if (state_->sstables.contains(sstId)) {
        throw std::invalid_argument("duplicate SST ID");
    }
    auto newState = std::make_shared<LsmStorageState>(*state_);
    newState->l0_sstables.insert(newState->l0_sstables.begin(), sstId);
    newState->sstables.emplace(sstId, std::move(table));
    state_ = std::move(newState);
}

uint32_t LsmStorageInner::nextSstId() noexcept {
    return next_sst_id_.fetch_add(1, std::memory_order_seq_cst);
}

void LsmStorageInner::put(std::span<const uint8_t> key, std::span<const uint8_t> value) {
    if (key.empty() || value.empty()) {
        throw std::invalid_argument("key and value must not be empty");
    }
    std::size_t estimatedSize = 0;
    {
        std::shared_lock guard(state_rwlock_);
        state_->memtable->put(key, value);
        estimatedSize = state_->memtable->approximateSize();
    }
    tryFreeze(estimatedSize);
}

void LsmStorageInner::del(std::span<const uint8_t> key) {
    if (key.empty()) {
        throw std::invalid_argument("key must not be empty");
    }
    std::size_t estimatedSize = 0;
    {
        std::shared_lock guard(state_rwlock_);
        state_->memtable->put(key, {});
        estimatedSize = state_->memtable->approximateSize();
    }
    tryFreeze(estimatedSize);
}

void LsmStorageInner::tryFreeze(std::size_t estimatedSize) {
    if (estimatedSize < options_.target_sst_size) {
        return;
    }
    std::unique_lock stateLock(state_lock_);
    std::size_t currentSize = 0;
    {
        std::shared_lock readGuard(state_rwlock_);
        currentSize = state_->memtable->approximateSize();
    }
    if (currentSize >= options_.target_sst_size) {
        forceFreezeMemtable(stateLock);
    }
}

void LsmStorageInner::forceFreezeMemtable(const std::unique_lock<std::mutex>& stateLockObserver) {
    if (!stateLockObserver.owns_lock() || stateLockObserver.mutex() != &state_lock_) {
        throw std::invalid_argument("forceFreezeMemtable requires state_lock_");
    }
    auto newMemtable = MemTable::create(nextSstId());
    std::unique_lock writeGuard(state_rwlock_);
    auto newState = std::make_shared<LsmStorageState>(*state_);
    newState->imm_memtables.insert(newState->imm_memtables.begin(), newState->memtable);
    newState->memtable = std::move(newMemtable);
    state_ = std::move(newState);
}

std::optional<std::vector<uint8_t>> LsmStorageInner::get(std::span<const uint8_t> key) const {
    if (key.empty()) {
        return std::nullopt;
    }
    std::shared_ptr<const LsmStorageState> snapshot;
    {
        std::shared_lock guard(state_rwlock_);
        snapshot = state_;
    }
    if (const auto found = snapshot->memtable->get(key)) {
        if (found->empty()) {
            return std::nullopt;
        }
        return found;
    }
    for (const std::shared_ptr<MemTable>& table : snapshot->imm_memtables) {
        if (const auto found = table->get(key)) {
            if (found->empty()) {
                return std::nullopt;
            }
            return found;
        }
    }
    for (const uint32_t sstId : snapshot->l0_sstables) {
        const auto found = snapshot->sstables.find(sstId);
        if (found == snapshot->sstables.end() || !found->second) {
            throw std::logic_error("L0 SSTable missing from snapshot");
        }
        const auto iter = SSTableIterator::createAndSeekToKey(found->second, key);
        if (iter.isValid() && compareKeys(iter.key(), key) == 0) {
            const auto value = iter.value();
            if (value.empty()) {
                return std::nullopt;
            }
            return std::vector<uint8_t>(value.begin(), value.end());
        }
    }
    return std::nullopt;
}

FusedIterator<LsmIterator> LsmStorageInner::scan(const Bound& lower, const Bound& upper) const {
    std::shared_ptr<const LsmStorageState> snapshot;
    {
        std::shared_lock guard(state_rwlock_);
        snapshot = state_;
    }
    std::vector<std::unique_ptr<MemTableIterator>> memIters;
    memIters.reserve(snapshot->imm_memtables.size() + 1);
    memIters.push_back(std::make_unique<MemTableIterator>(snapshot->memtable->scan(lower, upper)));
    for (const std::shared_ptr<MemTable>& table : snapshot->imm_memtables) {
        memIters.push_back(std::make_unique<MemTableIterator>(table->scan(lower, upper)));
    }
    auto memMerged = MergeIterator<MemTableIterator>::create(std::move(memIters));

    std::vector<std::unique_ptr<SSTableIterator>> sstIters;
    sstIters.reserve(snapshot->l0_sstables.size());
    for (const uint32_t sstId : snapshot->l0_sstables) {
        const auto found = snapshot->sstables.find(sstId);
        if (found == snapshot->sstables.end() || !found->second) {
            throw std::logic_error("L0 SSTable missing from snapshot");
        }
        const std::shared_ptr<const SSTable>& table = found->second;
        std::unique_ptr<SSTableIterator> iter;
        switch (lower.type()) {
        case BoundType::Unbounded:
            iter = std::make_unique<SSTableIterator>(SSTableIterator::createAndSeekToFirst(table));
            break;
        case BoundType::Included:
            iter = std::make_unique<SSTableIterator>(
                SSTableIterator::createAndSeekToKey(table, lower.key()));
            break;
        case BoundType::Excluded:
            iter = std::make_unique<SSTableIterator>(
                SSTableIterator::createAndSeekToKey(table, lower.key()));
            if (iter->isValid() && compareKeys(iter->key(), lower.key()) == 0) {
                iter->next();
            }
            break;
        }
        sstIters.push_back(std::move(iter));
    }
    auto sstMerged = MergeIterator<SSTableIterator>::create(std::move(sstIters));

    auto combined = LsmIteratorInner::create(std::move(memMerged), std::move(sstMerged));
    auto inner = LsmIterator::create(std::move(combined), upper, std::move(snapshot));
    return FusedIterator<LsmIterator>(std::move(inner));
}

std::mutex& LsmStorageInner::stateLock() const noexcept {
    return state_lock_;
}

std::shared_ptr<const LsmStorageState> LsmStorageInner::stateSnapshot() const {
    std::shared_lock guard(state_rwlock_);
    return state_;
}
