// lsmIterator.h
// 内部迭代器合并内存表和 L0 SST。墓碑和上界在这里丢掉，调用方只看到活记录。

#pragma once

#include "common/bound.h"
#include "iterators/mergeIterator.h"
#include "iterators/twoMergeIterator.h"
#include "lsmStorageEngine/lsmStorageState.h"
#include "memTable/memTableIterator.h"
#include "sst/sstIterator.h"

#include <cstddef>
#include <memory>
#include <span>

using LsmIteratorInner =
    TwoMergeIterator<MergeIterator<MemTableIterator>, MergeIterator<SSTableIterator>>;

class LsmIterator {
  public:
    static LsmIterator create(LsmIteratorInner inner, Bound endBound,
                              std::shared_ptr<const LsmStorageState> snapshot);

    LsmIterator(const LsmIterator&) = delete;
    LsmIterator& operator=(const LsmIterator&) = delete;
    LsmIterator(LsmIterator&&) noexcept = default;
    LsmIterator& operator=(LsmIterator&&) noexcept = default;
    ~LsmIterator() = default;

    bool isValid() const noexcept;
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;
    void next();
    std::size_t numActiveIterators() const noexcept;

  private:
    LsmIterator(LsmIteratorInner inner, Bound endBound,
                std::shared_ptr<const LsmStorageState> snapshot);

    void moveToNonDelete();

    // 快照声明在内部迭代器之前，析构时后释放，保证磁盘迭代器先结束。
    std::shared_ptr<const LsmStorageState> snapshot_;
    LsmIteratorInner inner_;
    Bound end_bound_;
    bool is_valid_{false};
};
