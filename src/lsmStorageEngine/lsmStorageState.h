// lsmStorageState.h
// 一份可拷贝的引擎快照。拷贝只增加 MemTable 的 shared_ptr 计数，供 CoW 换表。
// imm_memtables 下标 0 是最新冻结的表。l0 和各层先留空，Day 5 再填。

#pragma once

#include "lsmStorageEngine/lsmStorageOptions.h"
#include "memTable/memTable.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

class SSTable;

class LsmStorageState {
  public:
    LsmStorageState();
    LsmStorageState(const LsmStorageState& other);
    LsmStorageState& operator=(const LsmStorageState& other);
    LsmStorageState(LsmStorageState&& other) noexcept;
    LsmStorageState& operator=(LsmStorageState&& other) noexcept;
    ~LsmStorageState();

    static LsmStorageState create(const LsmStorageOptions& options);

    std::shared_ptr<MemTable> memtable;
    std::vector<std::shared_ptr<MemTable>> imm_memtables;
    std::vector<uint32_t> l0_sstables;
    std::vector<std::pair<std::size_t, std::vector<uint32_t>>> levels;
    std::unordered_map<uint32_t, std::shared_ptr<const SSTable>> sstables;
};
