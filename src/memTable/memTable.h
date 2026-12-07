// memTable.h
// 这是对于SkipList的封装，加入了tombstone机制和锁机制，实现了线程安全的存储。
// remove 写入一条墓碑，不从跳表里摘掉节点。键原先不在这张表里也要写入，这样它才能挡住更老层里的值。
// put 写入已有条目，覆盖同键上的旧值或旧墓碑；键不存在时也要插入，并且写入的条目 isTombstone 为
// false。 scan 要 results 先清空，再写入，避免出现一致性问题 显式删除 MemTable
// 的拷贝构造、拷贝赋值、移动构造和移动赋值

#pragma once

#include "skiplist/skiplist.h"
#include "memTableIterator.h"

#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// The entry of the MemTable.
// MemTable的条目。构成上是一个值和是否是tombstone标志位。true表示是tombstone，false表示是正常值。
template <typename ValueTemplate> struct MemTableEntry {
    ValueTemplate value;
    bool isTombstone;

    MemTableEntry() : value(ValueTemplate()), isTombstone(false) {}
    MemTableEntry(const ValueTemplate& value, bool isTombstone = false)
        : value(value), isTombstone(isTombstone) {}
};

template <typename KeyTemplate, typename ValueTemplate> class MemTable {
  public:
    // Maximum number of entries in the MemTable.
    // MemTable的最大尺寸 2MB
    // 这个大小不包括tail和head节点，只是实际上存储的内容的大小。
    // 不计算任何 forward 指针占用的空间，我们只计算 Key 的空间占用 + Value 的空间占用
    static const std::size_t MAX_SIZE = 2 * 1024 * 1024;

    // Constructor of MemTable.
    // 初始化跳表和锁。
    MemTable();

    // Destructor of MemTable.
    // 释放跳表和锁。
    ~MemTable();

    // Disable copy construction, copy assignment, move construction, and move assignment.
    // 禁止拷贝构造、拷贝赋值、移动构造和移动赋值。
    MemTable(const MemTable&) = delete;
    MemTable& operator=(const MemTable&) = delete;
    MemTable(MemTable&&) = delete;
    MemTable& operator=(MemTable&&) = delete;

    // Insert a key-value pair into the MemTable.
    // 插入一个键值对到MemTable。
    void put(const KeyTemplate& key, const ValueTemplate& value);

    // Remove a key from the MemTable.
    // MemTable中写入一条墓碑，不从跳表里摘掉节点。键原先不在这张表里也要写入，这样它才能挡住更老层里的值。
    void remove(const KeyTemplate& key);

    // Get a value from the MemTable.
    // 从MemTable中获取一个值。
    // 返回 nullopt 表示当前 MemTable 没有该 Key；有具体返回值则由 isTombstone 判断是否为墓碑。
    std::optional<MemTableEntry<ValueTemplate>> get(const KeyTemplate& key);

    // Scan the MemTable.
    // 扫描MemTable。
    void scan(const KeyTemplate& startKey, const KeyTemplate& endKey,
              std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>>& results);

    // Get the capacity of the MemTable.
    // 获取MemTable的容量。
    std::size_t approximate_size();

  private:
    // The skip list of the MemTable.
    // MemTable的跳表。
    SkipList<KeyTemplate, MemTableEntry<ValueTemplate>> skiplist;

    // The mutex of the MemTable.
    // MemTable的锁。
    std::mutex mutex;

    // Size of the MemTable.
    // 当前的memTable的容量大小
    std::size_t capacity;
};

// 写一个工具函数 getSize() 用这个函数判断Key 或者 Value的大小。
// 只支持 int、unsigned、float、double 和 std::string。数字按 sizeof，字符串按字符数。
template <typename Template> std::size_t getSize(const Template& item) {
    if constexpr (std::is_same_v<Template, std::string>) {
        return item.size();
    } else if constexpr (std::is_same_v<Template, int> || std::is_same_v<Template, unsigned> ||
                         std::is_same_v<Template, float> || std::is_same_v<Template, double>) {
        return sizeof(item);
    } else {
        static_assert(sizeof(Template) == 0,
                      "key and value only support int, unsigned, float, double, and std::string");
        return 0;
    }
}
