// 仅供 RAII 审查实例化 LsmStorageState 模板，不参与存储引擎本身。
#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmStorageEngine/lsmStorageState.h"

template class LsmStorageState<int, int>;
