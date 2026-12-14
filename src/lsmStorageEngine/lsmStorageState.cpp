// lsmStorageState.cpp
// 特殊成员放在这个翻译单元里定义，这样 unordered_map 析构时 SSTable 已经是完整类型。

#include "lsmStorageEngine/lsmStorageState.h"

#include "sst/sst.h"

LsmStorageState::LsmStorageState() = default;

LsmStorageState::LsmStorageState(const LsmStorageState&) = default;

LsmStorageState& LsmStorageState::operator=(const LsmStorageState&) = default;

LsmStorageState::LsmStorageState(LsmStorageState&&) noexcept = default;

LsmStorageState& LsmStorageState::operator=(LsmStorageState&&) noexcept = default;

LsmStorageState::~LsmStorageState() = default;

LsmStorageState LsmStorageState::create(const LsmStorageOptions&) {
    LsmStorageState state;
    state.memtable = MemTable::create(0);
    return state;
}
