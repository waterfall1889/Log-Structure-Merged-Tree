// lsmStorageInner.h
// 持有唯一的 LsmStorageState
// 在共享锁内转发给 mutableMemtable，实现线程安全的存储。
// 显式删除 LsmStorageInner 的拷贝构造、拷贝赋值、移动构造和移动赋值
// std::shared_mutex 允许多个线程同时拿共享锁，或者只让一个线程拿独占锁。
// LsmStorageInner 上的 std::shared_mutex 保护的是“当前用的是哪一张表”。
// put、remove、get 只是使用这张表，不把它换成另一张，所以拿共享锁；只有冻结、换表时才拿独占锁。
// 多个读写任务的线程可以同时进入引擎，再各自去排队拿 MemTable 的 mutex。
// 只有冻结、换表时才拿独占锁，那时会等正在进行的共享锁都放开，独占锁保证换表操作不会与持有共享锁的操作并发执行。

#pragma once

#include "lsmStorageEngine/lsmStorageState.h"
#include <shared_mutex>
#include <memory>
#include <optional>

template <typename KeyTemplate, typename ValueTemplate> class LsmStorageInner {
  public:
    LsmStorageInner();

    // 默认析构函数
    ~LsmStorageInner();

    // 禁止拷贝构造、拷贝赋值、移动构造和移动赋值
    LsmStorageInner(const LsmStorageInner&) = delete;
    LsmStorageInner& operator=(const LsmStorageInner&) = delete;
    LsmStorageInner(LsmStorageInner&&) = delete;
    LsmStorageInner& operator=(LsmStorageInner&&) = delete;

    // 写入一条条目。
    // put
    void put(const KeyTemplate& key, const ValueTemplate& value);

    // 写入一条墓碑。
    // remove
    void remove(const KeyTemplate& key);

    // 获取一条条目。
    // get
    std::optional<MemTableEntry<ValueTemplate>> get(const KeyTemplate& key);

    // 扫描
    // scan
    void scan(const KeyTemplate& startKey, const KeyTemplate& endKey,
              std::vector<std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>>& results);

  private:
    // 共享锁
    std::shared_mutex state_shared_mutex;

    // 唯一的 LsmStorageState
    // 持有唯一的 mutable MemTable
    std::unique_ptr<LsmStorageState<KeyTemplate, ValueTemplate>> state;

    // 获取当前可写表。
    // mutable MemTable 的引用。
    MemTable<KeyTemplate, ValueTemplate>& mutableMemtable();
};
