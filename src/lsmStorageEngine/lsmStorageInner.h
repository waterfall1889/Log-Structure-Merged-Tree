// lsmStorageInner.h
// 读路径先复制 state_ 目录清单指针，马上放开 tables_ptr_lock_。
// 冻结、刷盘等全局结构变更先拿 global_lock_ 排队，再做二次检查。

#pragma once

#include "common/bound.h"
#include "iterators/fusedIterator.h"
#include "lsmStorageEngine/lsmIterator.h"
#include "lsmStorageEngine/lsmStorageOptions.h"
#include "lsmStorageEngine/lsmStorageState.h"
#include "sst/blockCache.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <span>
#include <vector>

class LsmStorageInner {
  public:
    explicit LsmStorageInner(std::filesystem::path path, LsmStorageOptions options);
    ~LsmStorageInner() = default;

    LsmStorageInner(const LsmStorageInner&) = delete;
    LsmStorageInner& operator=(const LsmStorageInner&) = delete;
    LsmStorageInner(LsmStorageInner&&) = delete;
    LsmStorageInner& operator=(LsmStorageInner&&) = delete;

    static std::shared_ptr<LsmStorageInner> open(const std::filesystem::path& path,
                                                 LsmStorageOptions options);

    uint32_t nextSstId() noexcept;

    // 空键或空值抛 invalid_argument。写入后按估计大小尝试冻结。
    void put(std::span<const uint8_t> key, std::span<const uint8_t> value);
    // 空键抛 invalid_argument。删除写成空值墓碑。
    void del(std::span<const uint8_t> key);

    void tryFreeze(std::size_t estimatedSize);
    void forceFreezeMemtable(const std::unique_lock<std::mutex>& globalLockObserver);
    void forceFlushNextImmMemtable();
    void triggerFlush();

    static std::filesystem::path pathOfSstStatic(const std::filesystem::path& path, uint32_t id);
    std::filesystem::path pathOfSst(uint32_t id) const;

    // 命中墓碑立刻返回 nullopt，不再看更老的表。
    std::optional<std::vector<uint8_t>> get(std::span<const uint8_t> key) const;

    // 快照在放锁之后才建迭代器。上界和墓碑由 LsmIterator 处理。
    FusedIterator<LsmIterator> scan(const Bound& lower, const Bound& upper) const;

    std::mutex& globalLock() const noexcept;
    std::shared_ptr<const LsmStorageState> stateSnapshot() const;

    // 引擎持有的块缓存。Day 5/6 打开 SST 时传给 SSTable。
    std::shared_ptr<BlockCache> blockCache() const noexcept;

    // 测试和 Day 5 把一张已经写好的 L0 表挂进当前快照。下标 0 是最新的表。
    void addL0Sstable(std::shared_ptr<const SSTable> table);

  private:
    mutable std::shared_mutex tables_ptr_lock_;
    std::shared_ptr<const LsmStorageState> state_;
    mutable std::mutex global_lock_;
    std::filesystem::path path_;
    LsmStorageOptions options_;
    std::shared_ptr<BlockCache> block_cache_;
    std::atomic<uint32_t> next_sst_id_{1};
};
