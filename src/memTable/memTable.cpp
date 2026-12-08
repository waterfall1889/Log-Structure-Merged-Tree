#include "memTable/memTable.h"
#include <limits>
#include <stdexcept>

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>::MemTable() : capacity(0), skiplist() {}

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>::~MemTable() {}

template <typename KeyTemplate, typename ValueTemplate>
void MemTable<KeyTemplate, ValueTemplate>::put(const KeyTemplate& key, const ValueTemplate& value) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // Check if the key and value are within the maximum size.
    // 如果 Key 或者 Value 的大小超过限制，那么抛出异常。
    // key只允许支持 int / uint / float / double / std::string 类型
    // value只允许支持 int / uint / float / double / std::string 类型
    // 先写 一个工具函数 getSize() 用这个函数判断大小
    if (getSize(key) == 0) {
        throw std::invalid_argument("Key must not be empty.");
    }
    if (getSize(key) > SkipListNode<KeyTemplate, ValueTemplate>::MAX_KEY_SIZE ||
        getSize(value) > SkipListNode<KeyTemplate, ValueTemplate>::MAX_VALUE_SIZE) {
        throw std::invalid_argument("Key or Value size exceeds the maximum size.");
    }

    // 写入条目，键不存在时也要插入，并且写入的条目 isTombstone 为 false。
    skiplist.insert(key, MemTableEntry<ValueTemplate>(value, false));

    // 更新容量。
    // 累进计数，不考虑实际存储内容的大小，只考虑Key和Value的大小叠加，反映写入强度。
    // 加入边界保护，避免溢出问题。
    const std::size_t added = getSize(key) + getSize(value);
    if (added > std::numeric_limits<std::size_t>::max() - capacity) {
        capacity = std::numeric_limits<std::size_t>::max();
    } else {
        capacity += added;
    }
}

template <typename KeyTemplate, typename ValueTemplate>
void MemTable<KeyTemplate, ValueTemplate>::remove(const KeyTemplate& key) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // Check if the key and value are within the maximum size.
    // 如果 Key 的大小超过限制，那么抛出异常。
    // key只允许支持 int / uint / float / double / std::string 类型
    if (getSize(key) == 0) {
        throw std::invalid_argument("Key must not be empty.");
    }
    if (getSize(key) > SkipListNode<KeyTemplate, ValueTemplate>::MAX_KEY_SIZE) {
        throw std::invalid_argument("Key size exceeds the maximum size.");
    }

    // 写入墓碑，键不存在时也要插入，并且写入的条目 isTombstone 为 true。
    skiplist.insert(key, MemTableEntry<ValueTemplate>(ValueTemplate(), true));

    // 更新容量。
    // 加入边界保护，避免溢出问题。
    const std::size_t added = getSize(key) + getSize(ValueTemplate());
    if (added > std::numeric_limits<std::size_t>::max() - capacity) {
        capacity = std::numeric_limits<std::size_t>::max();
    } else {
        capacity += added;
    }
}

template <typename KeyTemplate, typename ValueTemplate>
std::optional<MemTableEntry<ValueTemplate>>
MemTable<KeyTemplate, ValueTemplate>::get(const KeyTemplate& key) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // 获取条目。
    return skiplist.get(key);
}

template <typename KeyTemplate, typename ValueTemplate>
void MemTable<KeyTemplate, ValueTemplate>::scan(
    const KeyTemplate& startKey, const KeyTemplate& endKey,
    std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>>& results) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // 清空结果。
    results.clear();

    // 扫描跳表。
    auto entries = skiplist.scan(startKey, endKey);

    // 写入结果。
    for (const auto& [key, entry] : entries) {
        results.push_back(std::make_pair(key, entry));
    }
}

template <typename KeyTemplate, typename ValueTemplate>
std::size_t MemTable<KeyTemplate, ValueTemplate>::approximate_size() {
    // 先拿锁，避免和其他线程冲突
    std::lock_guard<std::mutex> lock(mutex);

    // 返回容量。
    return this->capacity;
}
