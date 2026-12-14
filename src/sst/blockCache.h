// blockCache.h
// 按 (sst_id, block_idx) 缓存已解码的块。表头是最近使用的块，表尾是最久未使用的块。
// getOrInsert 的加载发生在锁外，回填时再检查是否已有并发插入。

#pragma once

#include "block/block.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

struct BlockCacheKey {
    uint32_t sst_id{0};
    uint32_t block_idx{0};

    bool operator==(const BlockCacheKey&) const noexcept = default;
};

struct BlockCacheKeyHash {
    std::size_t operator()(const BlockCacheKey& key) const noexcept {
        const uint64_t packed =
            (static_cast<uint64_t>(key.sst_id) << 32) | static_cast<uint64_t>(key.block_idx);
        return std::hash<uint64_t>{}(packed);
    }
};

class BlockCache {
  public:
    explicit BlockCache(std::size_t capacity);

    BlockCache(const BlockCache&) = delete;
    BlockCache& operator=(const BlockCache&) = delete;
    BlockCache(BlockCache&&) = delete;
    BlockCache& operator=(BlockCache&&) = delete;
    ~BlockCache() = default;

    // 容量为 0 时记一次未命中并返回空。命中会把该块挪到表头。
    std::shared_ptr<const Block> get(uint32_t sstId, uint32_t blockIdx);

    // 容量为 0 或 block 为空时不写入。已有键则覆盖并提升为最近使用。
    void put(uint32_t sstId, uint32_t blockIdx, std::shared_ptr<const Block> block);

    // 先查缓存。未命中时在锁外调用 loader，再回填。loader 抛出的异常不写入缓存。
    template <typename Loader>
    std::shared_ptr<const Block> getOrInsert(uint32_t sstId, uint32_t blockIdx, Loader&& loader);

    std::size_t size() const;
    std::size_t capacity() const noexcept;
    std::size_t hitCount() const noexcept;
    std::size_t missCount() const noexcept;
    void clear();

  private:
    struct Entry {
        BlockCacheKey key;
        std::shared_ptr<const Block> block;
    };

    using List = std::list<Entry>;

    // 调用方已经确认 loaded 非空，且容量大于 0。锁内完成二次检查、插入和淘汰。
    std::shared_ptr<const Block> adoptLoaded(uint32_t sstId, uint32_t blockIdx,
                                             std::shared_ptr<const Block> loaded);

    void evictIfNeeded();

    std::size_t capacity_;
    List lru_list_;
    std::unordered_map<BlockCacheKey, List::iterator, BlockCacheKeyHash> index_;
    mutable std::mutex mutex_;
    std::atomic<std::size_t> hit_count_{0};
    std::atomic<std::size_t> miss_count_{0};
};

template <typename Loader>
std::shared_ptr<const Block> BlockCache::getOrInsert(uint32_t sstId, uint32_t blockIdx,
                                                     Loader&& loader) {
    if (std::shared_ptr<const Block> cached = get(sstId, blockIdx)) {
        return cached;
    }
    std::shared_ptr<const Block> loaded = std::forward<Loader>(loader)();
    if (!loaded) {
        return nullptr;
    }
    if (capacity_ == 0) {
        return loaded;
    }
    return adoptLoaded(sstId, blockIdx, std::move(loaded));
}
