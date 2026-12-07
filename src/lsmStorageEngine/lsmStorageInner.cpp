#include "lsmStorageEngine/lsmStorageInner.h"

#include "lsmIterator/lsmIterator.h"

#include <utility>
#include <vector>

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

    // 若超过MAX_SIZE，则需要请求冻结mutable memTable。
    // 先放开共享锁，在锁外造好新表，再拿独占锁。
    lock.unlock();
    auto newMemtable = std::make_unique<MemTable<KeyTemplate, ValueTemplate>>();
    std::unique_lock<std::shared_mutex> exclusiveLock(state_shared_mutex);

    // 二次检查现在的mutable MemTable，避免不必要的额外冻结
    // 二次检查mutable MemTable 的当前容量
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return;
    }

    // 独占锁里只换指针。新表没有装上时，随本函数结束销毁。
    this->state->freezeAndBuildNewMutableMemtable(std::move(newMemtable));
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

    // 若超过MAX_SIZE，则需要请求冻结mutable memTable。
    // 先放开共享锁，在锁外造好新表，再拿独占锁。
    lock.unlock();
    auto newMemtable = std::make_unique<MemTable<KeyTemplate, ValueTemplate>>();
    std::unique_lock<std::shared_mutex> exclusiveLock(state_shared_mutex);

    // 二次检查现在的mutable MemTable，避免不必要的额外冻结
    // 二次检查mutable MemTable 的当前容量
    if (this->mutableMemtable().approximate_size() <
        MemTable<KeyTemplate, ValueTemplate>::MAX_SIZE) {
        return;
    }

    // 独占锁里只换指针。新表没有装上时，随本函数结束销毁。
    this->state->freezeAndBuildNewMutableMemtable(std::move(newMemtable));
}

template <typename KeyTemplate, typename ValueTemplate>
std::optional<MemTableEntry<ValueTemplate>>
LsmStorageInner<KeyTemplate, ValueTemplate>::get(const KeyTemplate& key) {
    // 查询不换表，拿共享锁。墓碑原样返回，由调用方查看 isTombstone。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);

    // 从mutable memTable中查询
    auto result = mutableMemtable().get(key);
    if (result.has_value()) {
        return result;
    }

    // 从新到旧查冻结表。共享锁一直拿着，避免换表改掉这份列表。
    // 每张表的 get 自己加锁并在返回前放开，这里不同时拿两张表的锁。
    for (auto& immutableMemtable : state->getImmutableMemtables()) {
        result = immutableMemtable->get(key);
        if (result.has_value()) {
            return result;
        }
    }

    // 如果都没有找到，返回空
    return std::nullopt;
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmStorageInner<KeyTemplate, ValueTemplate>::scan(
    const KeyTemplate& startKey, const KeyTemplate& endKey,
    std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>>& results) {
    // 拿共享锁。
    std::shared_lock<std::shared_mutex> lock(state_shared_mutex);

    // 对于每个memTable，设一个memTable Iterator去做单表扫描。
    // 扫描顺序：从新到旧。
    // 首先是mutable memTable，然后是immutableMemtables。
    std::vector<MemTableIterator<KeyTemplate, ValueTemplate>> iterators;
    iterators.push_back(
        MemTableIterator<KeyTemplate, ValueTemplate>(startKey, endKey, mutableMemtable()));
    for (auto& immutableMemtable : state->getImmutableMemtables()) {
        iterators.push_back(
            MemTableIterator<KeyTemplate, ValueTemplate>(startKey, endKey, *immutableMemtable));
    }

    // 扫描完成后，放出共享锁，避免长时间阻塞
    lock.unlock();

    // 利用mergeIterator合并所有扫描结果。
    MergeIterator<KeyTemplate, ValueTemplate> merged(std::move(iterators));

    // 利用lsmIterator遍历合并后的结果，过滤tombstone。
    LsmIterator<KeyTemplate, ValueTemplate> lsmIterator(std::move(merged));

    // results存储结果给调用方。
    results.clear();
    while (lsmIterator.isValid()) {
        results.push_back(lsmIterator.getCurrent());
        lsmIterator.next();
    }
}
