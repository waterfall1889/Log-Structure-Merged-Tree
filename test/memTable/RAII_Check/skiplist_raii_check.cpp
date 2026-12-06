// 仅供 RAII 审查实例化跳表模板，不参与存储引擎本身。
#include "skiplist.cpp"

template class SkipList<int, int>;
