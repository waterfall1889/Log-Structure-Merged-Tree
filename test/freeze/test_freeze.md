# 冻结部分的审查

不另开测试目标。格式、RAII、功能与内存仍走 `format-check`、`raii-check`、`modular-test`。入口仍是 `./test/memTable/run_all_memTable.sh`。

一次写入的大小是 `sizeof(int) + 1020 = 1024` 字节。`MemTable::MAX_SIZE` 是 2MB，正好 `2048 * 1024`。写满 2048 条才冻结一次。键 `1..3096` 只会冻出 1 张表，当前表里是 `2049..3096`。要看到 2 张冻结表，需要再写满一轮，也就是 4096 条。

`LsmStorageInner::get` 只查当前表。冻住的键用 `get` 读不到。冻结列表只有 `LsmStorageState::getImmutableMemtables()` 能看到。

## 1. 格式和 RAII

改动已经在 `lsmStorageState.h` 和 `lsmStorageInner.cpp` 里。

1. 把这两个源文件，以及下面新增的 `test/freeze/freeze_test.cpp`，列入 `cmake/format_check.cmake`。`format-check` 只检查，不改写。
2. RAII 沿用 `test/memTable/RAII_Check/` 里现有的 `lsm_storage_state_raii_check.cpp` 和 `lsm_storage_inner_raii_check.cpp`。它们会实例化带冻结函数的类。不新写类，不加新的 RAII 文件。
3. 跑 `format-check` 和 `raii-check`。不过就停，先改格式或所有权问题。

## 2. 功能、内存、并发

新测试写在 `test/freeze/freeze_test.cpp`。同一份源文件编两份：ASan + UBSan，以及 Valgrind Memcheck。接进现有的 `modular-test`，不改 `run_all_memTable.sh` 的目标名单。需要线程，链接 `Threads::Threads`。

### 超长键值被拒绝

对 `MemTable<std::string, std::string>` 和 `LsmStorageInner<std::string, std::string>` 各做一次。

1. 放入长度 `4 * 1024 + 1` 的键。`put` 抛异常，`approximate_size()` 仍是 0，`get` 没有这个键。
2. 放入长度 `1024 * 1024 + 1` 的值。同样抛异常，容量不变，键不在表里。
3. `LsmStorageState` 上做完这两次后，`getImmutableMemtables()` 仍是空的。超长写入不能触发冻结。

### 正好写满一张表

用 `LsmStorageInner<int, std::string>`。值是 1020 个 `a`。

1. 依次 `put(1)` 到 `put(2048)`。
2. `get(2048)` 没有值。这 2048 条都在刚冻住的那张表里，当前表是新的空表。
3. 再 `put(2049)`。`get(2049)` 能读到这 1020 个 `a`。冻结之后的写入进了新表。

### 两张冻结表

这一步用 `LsmStorageState<int, std::string>`，因为只有它能看见冻结列表。值仍是 1020 个 `a`。通过 `mutableMemtable()` 写入。

1. `put(1)` 到 `put(2048)`。此时容量刚好到 2MB，状态自己不会冻结，测试调用一次 `freezeAndBuildNewMutableMemtable()`。
2. 再对当前表 `put(2049)` 到 `put(4096)`，再调用一次冻结。
3. `getImmutableMemtables().size()` 是 2。下标 0 的表能 `get(4096)`，不能 `get(2048)`。下标 1 的表能 `get(2048)`，不能 `get(4096)`。
4. 当前 `mutableMemtable().get(2048)` 没有值。`id()` 是 2。

用 `Inner` 自动冻结复核同一批数据时，写 `1..4096`。`get(2048)` 和 `get(4096)` 都没有值，因为两张满表都已冻住。再 `put(4097)`，`get(4097)` 有值。

### 多线程

4 个线程同时对同一个 `LsmStorageInner<int, std::string>` 写。每个线程 600 个互不重复的 `int` 键，值仍是 1020 个 `a`。一共 2400 条，大于一张表，小于两张表。

1. 所有线程正常结束，不抛异常。
2. `get` 能读到的键多于 0，且少于 2400。0 表示空表也被冻走了；2400 表示写满后没有冻结。
3. 冻结之后再 `put` 一个新键，`get` 能读到。
4. 这份二进制用 ASan + UBSan 跑一遍，再用 Valgrind Memcheck 跑一遍。
