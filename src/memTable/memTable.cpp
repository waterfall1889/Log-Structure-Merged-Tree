#include "memTable/memTable.h"

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>::MemTable() : skiplist() {}

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>::~MemTable() {}

template <typename KeyTemplate, typename ValueTemplate>
void MemTable<KeyTemplate, ValueTemplate>::put(const KeyTemplate& key, const ValueTemplate& value) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // 写入条目，键不存在时也要插入，并且写入的条目 isTombstone 为 false。
    skiplist.insert(key, MemTableEntry<ValueTemplate>(value, false));
}

template <typename KeyTemplate, typename ValueTemplate>
void MemTable<KeyTemplate, ValueTemplate>::remove(const KeyTemplate& key) {
    // 加锁。
    std::lock_guard<std::mutex> lock(mutex);

    // 写入墓碑，键不存在时也要插入，并且写入的条目 isTombstone 为 true。
    skiplist.insert(key, MemTableEntry<ValueTemplate>(ValueTemplate(), true));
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
