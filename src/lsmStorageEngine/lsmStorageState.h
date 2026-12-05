// lsmStorageState.h
// LSM 当前的结构。这一节只持有编号为 0 的那一张可写 MemTable。
// put、remove、get 由 LsmStorageInner 在共享锁内转发给这张表。

#pragma once

#include "memTable/memTable.h"

#include <cstddef>
#include <memory>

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

  private:
    std::size_t memtableId;
    std::unique_ptr<MemTable<KeyTemplate, ValueTemplate>> memtable;
};

template <typename KeyTemplate, typename ValueTemplate>
LsmStorageState<KeyTemplate, ValueTemplate>::LsmStorageState()
    : memtableId(0), memtable(std::make_unique<MemTable<KeyTemplate, ValueTemplate>>()) {}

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
