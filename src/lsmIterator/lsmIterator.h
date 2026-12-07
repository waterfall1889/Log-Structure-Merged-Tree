// lsmIterator.h
// 包住已经合并好的 MergeIterator，跳过墓碑。
// 当前位置由内层迭代器保存。

#pragma once

#include "mergeIterator/mergeIterator.h"

template <typename KeyTemplate, typename ValueTemplate> class LsmIterator {
  private:
    // 合并迭代器。同一个键只留最新一条，墓碑仍在其中。
    MergeIterator<KeyTemplate, ValueTemplate> mergeIterator;

    // 从当前位置起跳过墓碑，直到活着的键或内层结束。
    void skipTombstones();

  public:
    // 接收一份合并结果，并先跳过开头的墓碑。
    LsmIterator(MergeIterator<KeyTemplate, ValueTemplate> mergeIterator);

    LsmIterator(LsmIterator&& other) noexcept;
    LsmIterator& operator=(LsmIterator&& other) noexcept;

    ~LsmIterator() = default;

    LsmIterator(const LsmIterator&) = delete;
    LsmIterator& operator=(const LsmIterator&) = delete;

    bool isValid() const;

    const std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>& getCurrent() const;

    void next();
};
