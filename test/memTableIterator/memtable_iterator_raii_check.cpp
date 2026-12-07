// 仅供 RAII 审查实例化 MemTableIterator 模板，不参与存储引擎本身。
#include "skiplist.cpp"
#include "memTable/memTable.cpp"

template class MemTableIterator<int, std::string>;
