// lsmStorageInner.cpp

#include "lsmStorageEngine/lsmStorageInner.h"

#include "common/bytes.h"
#include "sst/bloom.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <cstdio>
#include <stdexcept>
#include <utility>

namespace {

bool keyWithin(std::span<const uint8_t> userKey, std::span<const uint8_t> tableFirst,
               std::span<const uint8_t> tableLast) {
    return compareKeys(tableFirst, userKey) <= 0 && compareKeys(userKey, tableLast) <= 0;
}

bool rangeOverlap(const Bound& userBegin, const Bound& userEnd, std::span<const uint8_t> tableFirst,
                  std::span<const uint8_t> tableLast) {
    if (userBegin.type() != BoundType::Unbounded && userEnd.type() != BoundType::Unbounded) {
        const auto cmp = compareKeys(userBegin.key(), userEnd.key());
        if (cmp > 0) {
            return false;
        }
        if (cmp == 0 &&
            (userBegin.type() == BoundType::Excluded || userEnd.type() == BoundType::Excluded)) {
            return false;
        }
    }
    if (userEnd.type() == BoundType::Excluded && compareKeys(userEnd.key(), tableFirst) <= 0) {
        return false;
    }
    if (userEnd.type() == BoundType::Included && compareKeys(userEnd.key(), tableFirst) < 0) {
        return false;
    }
    if (userBegin.type() == BoundType::Excluded && compareKeys(userBegin.key(), tableLast) >= 0) {
        return false;
    }
    if (userBegin.type() == BoundType::Included && compareKeys(userBegin.key(), tableLast) > 0) {
        return false;
    }
    return true;
}

} // namespace

LsmStorageInner::LsmStorageInner(std::filesystem::path path, LsmStorageOptions options)
    : state_(std::make_shared<const LsmStorageState>(LsmStorageState::create(options))),
      path_(std::move(path)), options_(options),
      block_cache_(std::make_shared<BlockCache>(options_.block_cache_capacity)) {}

std::shared_ptr<LsmStorageInner> LsmStorageInner::open(const std::filesystem::path& path,
                                                       LsmStorageOptions options) {
    if (path.empty()) {
        throw std::invalid_argument("storage path must not be empty");
    }
    if (std::filesystem::exists(path)) {
        if (!std::filesystem::is_directory(path)) {
            throw std::runtime_error("storage path is not a directory");
        }
    } else {
        std::filesystem::create_directories(path);
    }
    return std::make_shared<LsmStorageInner>(path, options);
}

std::filesystem::path LsmStorageInner::pathOfSstStatic(const std::filesystem::path& path,
                                                       uint32_t id) {
    char name[32];
    std::snprintf(name, sizeof(name), "%05u.sst", id);
    return path / name;
}

std::filesystem::path LsmStorageInner::pathOfSst(uint32_t id) const {
    return pathOfSstStatic(path_, id);
}

std::shared_ptr<BlockCache> LsmStorageInner::blockCache() const noexcept {
    return block_cache_;
}

void LsmStorageInner::addL0Sstable(std::shared_ptr<const SSTable> table) {
    if (!table) {
        throw std::invalid_argument("SSTable must not be null");
    }
    std::unique_lock<std::mutex> globalLockGuard(global_lock_);
    std::unique_lock<std::shared_mutex> writeGuard(tables_ptr_lock_);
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
        std::shared_lock guard(tables_ptr_lock_);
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
        std::shared_lock guard(tables_ptr_lock_);
        state_->memtable->put(key, {});
        estimatedSize = state_->memtable->approximateSize();
    }
    tryFreeze(estimatedSize);
}

void LsmStorageInner::tryFreeze(std::size_t estimatedSize) {
    if (estimatedSize < options_.target_sst_size) {
        return;
    }
    std::unique_lock globalLockGuard(global_lock_);
    std::size_t currentSize = 0;
    {
        std::shared_lock readGuard(tables_ptr_lock_);
        currentSize = state_->memtable->approximateSize();
    }
    if (currentSize >= options_.target_sst_size) {
        forceFreezeMemtable(globalLockGuard);
    }
}

void LsmStorageInner::forceFreezeMemtable(const std::unique_lock<std::mutex>& globalLockObserver) {
    if (!globalLockObserver.owns_lock() || globalLockObserver.mutex() != &global_lock_) {
        throw std::invalid_argument("forceFreezeMemtable requires global_lock_");
    }
    auto newMemtable = MemTable::create(nextSstId());
    std::unique_lock writeGuard(tables_ptr_lock_);
    auto newState = std::make_shared<LsmStorageState>(*state_);
    newState->imm_memtables.insert(newState->imm_memtables.begin(), newState->memtable);
    newState->memtable = std::move(newMemtable);
    state_ = std::move(newState);
}

void LsmStorageInner::forceFlushNextImmMemtable() {
    std::unique_lock<std::mutex> globalLockGuard(global_lock_);
    std::shared_ptr<MemTable> memtableToFlush;
    {
        std::shared_lock readGuard(tables_ptr_lock_);
        if (state_->imm_memtables.empty()) {
            return;
        }
        memtableToFlush = state_->imm_memtables.back();
    }

    const uint32_t sstId = memtableToFlush->id();
    if (memtableToFlush->isEmpty()) {
        std::unique_lock writeGuard(tables_ptr_lock_);
        auto newState = std::make_shared<LsmStorageState>(*state_);
        if (newState->imm_memtables.empty() || newState->imm_memtables.back()->id() != sstId) {
            throw std::logic_error("oldest immutable memtable changed during flush");
        }
        newState->imm_memtables.pop_back();
        state_ = std::move(newState);
        return;
    }

    SSTBuilder builder(options_.block_size);
    memtableToFlush->flush(builder);
    auto sst = std::make_shared<const SSTable>(
        builder.build(pathOfSst(sstId).string(), sstId, block_cache_));

    {
        std::unique_lock writeGuard(tables_ptr_lock_);
        auto newState = std::make_shared<LsmStorageState>(*state_);
        if (newState->imm_memtables.empty() || newState->imm_memtables.back()->id() != sstId) {
            throw std::logic_error("oldest immutable memtable changed during flush");
        }
        if (newState->sstables.contains(sstId)) {
            throw std::logic_error("duplicate SST ID during flush");
        }
        newState->imm_memtables.pop_back();
        newState->l0_sstables.insert(newState->l0_sstables.begin(), sstId);
        newState->sstables.emplace(sstId, std::move(sst));
        state_ = std::move(newState);
    }
}

void LsmStorageInner::triggerFlush() {
    bool shouldFlush = false;
    {
        std::shared_lock readGuard(tables_ptr_lock_);
        shouldFlush = state_->imm_memtables.size() >= options_.num_memtable_limit;
    }
    if (shouldFlush) {
        forceFlushNextImmMemtable();
    }
}

std::optional<std::vector<uint8_t>> LsmStorageInner::get(std::span<const uint8_t> key) const {
    if (key.empty()) {
        return std::nullopt;
    }
    std::shared_ptr<const LsmStorageState> snapshot;
    {
        std::shared_lock guard(tables_ptr_lock_);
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
    const uint32_t keyHash = Bloom::hashKey(key);
    for (const uint32_t sstId : snapshot->l0_sstables) {
        const auto found = snapshot->sstables.find(sstId);
        if (found == snapshot->sstables.end() || !found->second) {
            throw std::logic_error("L0 SSTable missing from snapshot");
        }
        const std::shared_ptr<const SSTable>& table = found->second;
        if (!keyWithin(key, table->firstKey(), table->lastKey())) {
            continue;
        }
        if (!table->mayContainHash(keyHash)) {
            continue;
        }
        const auto iter = SSTableIterator::createAndSeekToKey(table, key);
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
        std::shared_lock guard(tables_ptr_lock_);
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
        if (!rangeOverlap(lower, upper, table->firstKey(), table->lastKey())) {
            continue;
        }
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

std::mutex& LsmStorageInner::globalLock() const noexcept {
    return global_lock_;
}

std::shared_ptr<const LsmStorageState> LsmStorageInner::stateSnapshot() const {
    std::shared_lock guard(tables_ptr_lock_);
    return state_;
}
