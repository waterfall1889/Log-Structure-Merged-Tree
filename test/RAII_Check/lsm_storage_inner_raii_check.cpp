// 仅供 RAII 审查实例化 LsmStorageInner 模板，不参与存储引擎本身。
#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"

template class LsmStorageInner<int, int>;
