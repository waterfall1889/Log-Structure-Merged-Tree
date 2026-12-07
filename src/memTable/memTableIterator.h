// memTableIterator.h
// memTable层级上的迭代器，支持对于memTable进行顺序的迭代扫描。
// 迭代器有独立的数据生命周期。在需要遍历memTable时，被memTable创建一个；当任务周期完成后，迭代器被销毁和回收。
// 支持范围扫描的起点和终点。

#pragma once

#include <vector>
#include <utility>
#include <cstddef>
#include <stdexcept>

template <typename ValueTemplate> class MemTableEntry;
template <typename KeyTemplate, typename ValueTemplate> class MemTable;

template <typename KeyTemplate, typename ValueTemplate> class MemTableIterator {
  private:
    // 存储memTable的entries
    // 保留墓碑标记
    std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>> iteratorEntries;

    // 当前迭代器的下标
    std::size_t current_index;

    friend struct MemTableIteratorIndex;

  public:
    // 构造函数
    MemTableIterator(const KeyTemplate& start_key, const KeyTemplate& end_key,
                     MemTable<KeyTemplate, ValueTemplate>& mem_table)
        : current_index(0) {
        // 范围是双闭合区间，同skiplist定义一致，都包含起点和终点。
        // 调用memTable类的扫描函数，将扫描结果存储到iteratorEntries中
        mem_table.scan(start_key, end_key, iteratorEntries);
    }

    // 移动构造。数据和当前下标一起带走，原对象下标归零。
    MemTableIterator(MemTableIterator&& other) noexcept
        : iteratorEntries(std::move(other.iteratorEntries)), current_index(other.current_index) {
        other.current_index = 0;
    }

    // 析构函数
    ~MemTableIterator() = default;

    // 禁止拷贝构造
    MemTableIterator(const MemTableIterator&) = delete;
    MemTableIterator& operator=(const MemTableIterator&) = delete;

    // 移动赋值。数据和当前下标一起带走，原对象下标归零。
    MemTableIterator& operator=(MemTableIterator&& other) noexcept {
        if (this != &other) {
            iteratorEntries = std::move(other.iteratorEntries);
            current_index = other.current_index;
            other.current_index = 0;
        }
        return *this;
    }

    // 辅助函数
    // 判断下标是否有效
    bool isValid() const {
        return current_index < iteratorEntries.size();
    }

    // 获取当前迭代器下标位置的键值对
    const std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>& getCurrent() const {
        if (!isValid()) {
            throw std::out_of_range("Iterator is out of range");
        }
        return iteratorEntries[current_index];
    }

    // 迭代器前进一步
    void next() {
        if (!isValid()) {
            return; // 如果下标无效，则不进行任何操作
        }
        ++current_index; // 下标自增1
    }
};
