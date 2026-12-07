// 仅供 RAII 审查实例化 MergeIterator 模板，不参与存储引擎本身。
#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "mergeIterator/mergeIterator.cpp"

template class MergeIterator<int, std::string>;
