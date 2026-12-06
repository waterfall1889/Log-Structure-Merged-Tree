// lsmStorageState.h
// LSM 当前的结构。这一节只持有编号为 0 的那一张可写 MemTable。
// put、remove、get 由 LsmStorageInner 在共享锁内转发给这张表。

#pragma once

#include "memTable/memTable.h"

#include <vector>
#include <cstddef>
#include <memory>
#include <utility>

template <typename KeyTemplate, typename ValueTemplate> class LsmStorageState {
  public:
    // 创建编号为 0 的空可写表。
    LsmStorageState();

    ~LsmStorageState();

    // 禁止拷贝和移动。换表时替换内部指针，不搬走整个状态。
    LsmStorageState(const LsmStorageState&) = delete;
    LsmStorageState& operator=(const LsmStorageState&) = delete;
    LsmStorageState(LsmStorageState&&) = delete;
    LsmStorageState& operator=(LsmStorageState&&) = delete;

    // 当前可写表的编号。
    std::size_t id() const;

    // 当前可写表。调用方必须已持有保护本状态的锁。
    MemTable<KeyTemplate, ValueTemplate>& mutableMemtable();

    // 获取当前的immutable memTables，容器存储全体immutable memTables的指针。等待flush到磁盘。
    std::vector<std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>>>& getImmutableMemtables();

    // 冻结当前表。新表由调用方在锁外造好，这里只替换指针。
    void freezeAndBuildNewMutableMemtable(
        std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>> newMemtable);

  private:
    std::size_t memtableId;
    // 唯一一个可写memTable的指针。
    std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>> memtable;

    // 当前的immutable memTables，容器存储全体immutable memTables的指针。等待flush到磁盘。
    std::vector<std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>>> immutableMemtables;
};

template <typename KeyTemplate, typename ValueTemplate>
LsmStorageState<KeyTemplate, ValueTemplate>::LsmStorageState()
    : memtableId(0), memtable(std::make_unique<MemTable<KeyTemplate, ValueTemplate>>()),
      immutableMemtables() {}

template <typename KeyTemplate, typename ValueTemplate>
LsmStorageState<KeyTemplate, ValueTemplate>::~LsmStorageState() {}

template <typename KeyTemplate, typename ValueTemplate>
size_t LsmStorageState<KeyTemplate, ValueTemplate>::id() const {
    return memtableId;
}

template <typename KeyTemplate, typename ValueTemplate>
MemTable<KeyTemplate, ValueTemplate>&
LsmStorageState<KeyTemplate, ValueTemplate>::mutableMemtable() {
    return *memtable;
}

template <typename KeyTemplate, typename ValueTemplate>
std::vector<std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>>>&
LsmStorageState<KeyTemplate, ValueTemplate>::getImmutableMemtables() {
    return immutableMemtables;
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmStorageState<KeyTemplate, ValueTemplate>::freezeAndBuildNewMutableMemtable(
    std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>> newMemtable) {
    // 调用方已经造好新表。这里只把旧表放到冻结列表开头，并换上新表。
    immutableMemtables.insert(immutableMemtables.begin(), std::move(memtable));
    memtable = std::move(newMemtable);
    memtableId++;
}
