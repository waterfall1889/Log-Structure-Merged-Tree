// lsmStorageOptions.h
// Week 1 的引擎参数。WAL 和 memtable 数量上限先记下，刷盘时再用。

#pragma once

#include <cstddef>

struct LsmStorageOptions {
    std::size_t block_size{4096};
    std::size_t block_cache_capacity{1024};
    std::size_t target_sst_size{2 * 1024 * 1024};
    std::size_t num_memtable_limit{50};
    bool enable_wal{false};

    static LsmStorageOptions defaultForWeek1Test() {
        return LsmStorageOptions{};
    }

    static LsmStorageOptions defaultForWeek1Day6Test() {
        LsmStorageOptions options{};
        options.num_memtable_limit = 2;
        return options;
    }
};
