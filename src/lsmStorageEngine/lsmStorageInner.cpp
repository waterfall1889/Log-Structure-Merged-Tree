#include "lsmStorageEngine/lsmStorageInner.h"

template <typename KeyTemplate, typename ValueTemplate>
LsmStorageInner<KeyTemplate, ValueTemplate>::LsmStorageInner()
    : state(std::make_unique<LsmStorageState<KeyTemplate, ValueTemplate>>()) {}

template <typename KeyTemplate, typename ValueTemplate>
LsmStorageInner<KeyTemplate, ValueTemplate>::~LsmStorageInner() {}

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>&
LsmStorageInner<KeyTemplate, ValueTemplate>::mutableMemtable() {
    // 调用方已经持有共享锁。这里只取出当前表，不再加锁。
    return state->mutableMemtable();
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmStorageInner<KeyTemplate, ValueTemplate>::put(const KeyTemplate& key,
                                                      const ValueTemplate& value) {
    // 拿共享锁。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);
    // 写入mutable memTable
    this->mutableMemtable().put(key, value);
    // 查询现在的memTable大小，若不足MAX_SIZE，则直接返回并释放共享锁
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return; // 自动释放共享锁
    }

    // 若超过MAX_SIZE，则需要请求冻结mutable memTable
    // 先放出共享锁，然后要求独占锁
    lock.unlock();
    std::unique_lock<std::shared_mutex> exclusiveLock(state_shared_mutex);

    // 二次检查现在的mutable MemTable，避免不必要的额外冻结
    // 二次检查mutable MemTable 的当前容量
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return;
    }

    // 冻结当前的mutable memTable，创建新的mutable memTable，并将其添加到immutable memTables中。
    this->state->freezeAndBuildNewMutableMemtable();
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmStorageInner<KeyTemplate, ValueTemplate>::remove(const KeyTemplate& key) {
    // 拿共享锁。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);

    // 写入mutable memTable
    this->mutableMemtable().remove(key);
    // 查询现在的memTable大小，若不足MAX_SIZE，则直接返回并释放共享锁
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return; // 自动释放共享锁
    }

    // 若超过MAX_SIZE，则需要请求冻结mutable memTable
    // 先放出共享锁，然后要求独占锁
    lock.unlock();
    std::unique_lock<std::shared_mutex> exclusiveLock(state_shared_mutex);

    // 二次检查现在的mutable MemTable，避免不必要的额外冻结
    // 二次检查mutable MemTable 的当前容量
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return;
    }

    // 冻结当前的mutable memTable，创建新的mutable memTable，并将其添加到immutable memTables中。
    this->state->freezeAndBuildNewMutableMemtable();
}

template <typename KeyTemplate, typename ValueTemplate>
std::optional<MemTableEntry<ValueTemplate>>
LsmStorageInner<KeyTemplate, ValueTemplate>::get(const KeyTemplate& key) {
    // 查询不换表，拿共享锁。墓碑原样返回，由调用方查看 isTombstone。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);
    return mutableMemtable().get(key);
}
