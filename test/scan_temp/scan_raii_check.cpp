// 仅供 RAII 审查实例化带 scan 的 LsmStorageInner，不参与存储引擎本身。
#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmIterator/lsmIterator.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"

template class LsmStorageInner<int, std::string>;
