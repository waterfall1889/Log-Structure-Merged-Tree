// blockCache.cpp

#include "sst/blockCache.h"

BlockCache::BlockCache(std::size_t capacity) : capacity_(capacity) {}

std::shared_ptr<const Block> BlockCache::get(uint32_t sstId, uint32_t blockIdx) {
    if (capacity_ == 0) {
        miss_count_.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto found = index_.find(BlockCacheKey{sstId, blockIdx});
    if (found == index_.end()) {
        miss_count_.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    lru_list_.splice(lru_list_.begin(), lru_list_, found->second);
    hit_count_.fetch_add(1, std::memory_order_relaxed);
    return found->second->block;
}

void BlockCache::put(uint32_t sstId, uint32_t blockIdx, std::shared_ptr<const Block> block) {
    if (capacity_ == 0 || !block) {
        return;
    }
    std::lock_guard lock(mutex_);
    const BlockCacheKey key{sstId, blockIdx};
    const auto found = index_.find(key);
    if (found != index_.end()) {
        found->second->block = std::move(block);
        lru_list_.splice(lru_list_.begin(), lru_list_, found->second);
        return;
    }
    lru_list_.push_front(Entry{key, std::move(block)});
    index_.emplace(key, lru_list_.begin());
    evictIfNeeded();
}

std::shared_ptr<const Block> BlockCache::adoptLoaded(uint32_t sstId, uint32_t blockIdx,
                                                     std::shared_ptr<const Block> loaded) {
    std::lock_guard lock(mutex_);
    const BlockCacheKey key{sstId, blockIdx};
    const auto found = index_.find(key);
    if (found != index_.end()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, found->second);
        return found->second->block;
    }
    lru_list_.push_front(Entry{key, std::move(loaded)});
    index_.emplace(key, lru_list_.begin());
    std::shared_ptr<const Block> stored = lru_list_.front().block;
    evictIfNeeded();
    return stored;
}

void BlockCache::evictIfNeeded() {
    if (index_.size() <= capacity_) {
        return;
    }
    index_.erase(lru_list_.back().key);
    lru_list_.pop_back();
}

std::size_t BlockCache::size() const {
    std::lock_guard lock(mutex_);
    return index_.size();
}

std::size_t BlockCache::capacity() const noexcept {
    return capacity_;
}

std::size_t BlockCache::hitCount() const noexcept {
    return hit_count_.load(std::memory_order_relaxed);
}

std::size_t BlockCache::missCount() const noexcept {
    return miss_count_.load(std::memory_order_relaxed);
}

void BlockCache::clear() {
    std::lock_guard lock(mutex_);
    index_.clear();
    lru_list_.clear();
}
