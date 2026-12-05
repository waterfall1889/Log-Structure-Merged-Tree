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
    // 写入不换表，拿共享锁。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);
    mutableMemtable().put(key, value);
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmStorageInner<KeyTemplate, ValueTemplate>::remove(const KeyTemplate& key) {
    // 写入墓碑不换表，拿共享锁。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);
    mutableMemtable().remove(key);
}

template <typename KeyTemplate, typename ValueTemplate>
std::optional<MemTableEntry<ValueTemplate>>
LsmStorageInner<KeyTemplate, ValueTemplate>::get(const KeyTemplate& key) {
    // 查询不换表，拿共享锁。墓碑原样返回，由调用方查看 isTombstone。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);
    return mutableMemtable().get(key);
}
