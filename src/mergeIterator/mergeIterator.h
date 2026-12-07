// mergeIterator.h
// 合并多个 MemTableIterator。下标越小，对应的表越新。
// 构造时用局部小顶堆完成排序和去重，结果放进 mergedEntries。墓碑保留。
// 空迭代器不进入堆。合并过程中耗尽的迭代器留在原下标。合并结束后清空工作区。

#pragma once

#include "memTable/memTable.h"

#include <cstddef>
#include <queue>
#include <stdexcept>
#include <utility>
#include <vector>

// 小顶堆的节点。key 是入堆时的副本。iterator_index 越小，来源越新。
template <typename KeyTemplate> struct HeapItem {
    KeyTemplate key;
    std::size_t iterator_index;

    HeapItem(const KeyTemplate& key, std::size_t iterator_index)
        : key(key), iterator_index(iterator_index) {}
};

// priority_queue 是大顶堆。operator() 为 true 表示 left 的优先级更低。
template <typename KeyTemplate> struct HeapItemCompare {
    bool operator()(const HeapItem<KeyTemplate>& left, const HeapItem<KeyTemplate>& right) const {
        if (right.key < left.key) {
            return true;
        }
        if (left.key < right.key) {
            return false;
        }
        return right.iterator_index < left.iterator_index;
    }
};

template <typename KeyTemplate, typename ValueTemplate> class MergeIterator {
  private:
    // 从新到旧排列。合并完成后清空。
    std::vector<MemTableIterator<KeyTemplate, ValueTemplate>> simpleIterators;

    // 已排序、已去重的结果。同一个键只保留最新的一条，墓碑也保留。
    std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>> mergedEntries;

    std::size_t current_index;

    friend struct MergeIteratorIndex;

  public:
    MergeIterator(std::vector<MemTableIterator<KeyTemplate, ValueTemplate>> iterators);

    MergeIterator(MergeIterator&& other) noexcept;
    MergeIterator& operator=(MergeIterator&& other) noexcept;

    ~MergeIterator() = default;

    MergeIterator(const MergeIterator&) = delete;
    MergeIterator& operator=(const MergeIterator&) = delete;

    bool isValid() const;

    const std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>& getCurrent() const;

    void next();
};
