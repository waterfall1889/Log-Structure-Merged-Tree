# Log-Structure-Merged Tree 技术日志

---

## Week 1 架构总览（Day 1 ~ Day 5 简记）

重构后的 Week 1 引擎全部以字节序列（`std::vector<uint8_t>` / `std::span<const uint8_t>`）作为键值模型，空值表示墓碑，模块按读写层次拆分：

- **Day 1（MemTable 与冻结）**：`SkipList` 作为底层有序内存索引，`MemTable` 用表内 `std::shared_mutex` 保护并发读写，并累计 `approximate_size_`。`LsmStorageState` 仅保存活跃表指针、不可变表列表和磁盘表目录；`LsmStorageInner` 通过 CoW 切换 `std::shared_ptr<const LsmStorageState>` 完成冻结与换表。
- **Day 2（范围扫描与合并迭代器）**：实现 `MemTableIterator`（构表时持读锁复制区间，放锁后迭代）、`MergeIterator<I>`（最小堆归并同类迭代器，下标越小越新，同键丢弃旧版本）、`LsmIterator`（过滤墓碑并截断上界）与 `FusedIterator<I>`（耗尽与异常熔断）。
- **Day 3（Block 编码与迭代）**：实现 `Block`、`BlockBuilder` 与 `BlockIterator`，采用大端序编码数据区、条目偏移数组与条目总数；支持单条超 `target_size` 的首条目写入及完整解码校验。
- **Day 4（SSTable 与 BlockCache）**：实现 `SSTBuilder`、`FileObject`、`SSTable`、`SSTableIterator` 与线程安全 LRU `BlockCache`。打开 SST 时仅将块元数据加载进内存，数据块按 `(sst_id, block_index)` 按需读取并缓存。
- **Day 5（Read Path）**：实现 `TwoMergeIterator<A, B>` 合并内存迭代器与磁盘 L0 迭代器（同键左侧内存优先），打通 `LsmStorageInner::get` 与 `LsmStorageInner::scan` 跨活跃表、冻结表、L0 SST 的完整读路径，并由 `LsmIterator` 持有只读目录清单指针保证扫描期视图隔离。

---

## Day 6：Write Path（刷盘、后台触发与 SST 过滤）

今天完成 Week 1 收官章节：重命名引擎双锁消除命名歧义、实现 L0 刷盘（Task 1）、封装带后台定时刷盘与优雅关闭的 `MiniLsm`（Task 2），并在读路径接入基于键范围的 SST 过滤优化（Task 3），跑通 Week 1 全模块审查与测试。

### 锁重构与 CoW 协作模型

此前从 Rust 原教材直译的 `state_lock_` 与 `state_rwlock_` 在 C++ 中极易混淆，本次全仓库重构为职责直观的命名（涉及 `lsmStorageInner.h/.cpp` 及 Day 1 / Day 2 / Day 5 测试）：

- **`global_lock_`（`std::mutex`，对外 `globalLock()`）**：管理全局表结构变更的排队权。只有会改变表位置、性质或增删表的流程（`freeze`、`flush`、后续 `compaction`）才需要获取它，普通 `get` / `scan` / `put` / `del` 完全不碰这把锁。
- **`tables_ptr_lock_`（`std::shared_mutex`）**：保护 `LsmStorageInner::state_` 这根指向总表目录清单（活跃 `memtable`、`imm_memtables`、L0 及后续各层 `SSTable` 指针）的指针。
  - `get` / `scan` 拿读锁复制 `state_` 指针后立刻放锁，无锁查表和读盘。
  - `put` / `del` 拿读锁直到 `MemTable::put` 完成才放锁，保证冻结拿写锁换表前不会有并发写入漏进已冻结的表。
  - 换表目录时仅在最后的 CoW 切换阶段短暂拿写锁：浅拷贝 `*state_`（只复制 `shared_ptr` 与 ID，不拷贝跳表或磁盘数据）生成新副本，在副本上改结构，再通过 `state_ = std::move(newState)` 完成切换。正在扫描的老读线程凭自己持有的旧 `shared_ptr<const LsmStorageState>` 照常读完，离开作用域后旧清单与已淘汰的旧内存表自动回收。
- 严格遵守单一加锁顺序：`global_lock_` → `tables_ptr_lock_` → `MemTable::rw_mutex_`，杜绝死锁。

### Task 1：Flush Memtable to SST

1. **`MemTable::flush` 缩锁**（`src/memTable/memTable.cpp`）：将 `rw_mutex_` 读锁范围收缩到只包住 `map_.scan(...)`，释放锁后再逐条写入 `SSTBuilder`。
2. **目录自动创建与测试路径清理**：
   - `LsmStorageInner::open` 校验空路径与非目录路径，目录不存在时调用 `std::filesystem::create_directories`。
   - 将 Day 1、Day 2、BlockCache 旧测试传给 `open` 的裸相对路径改为临时目录下的 RAII `TempDir`，避免跑测试在仓库根目录残留空目录。
3. **SST 命名与刷盘实现**（`src/lsmStorageEngine/lsmStorageInner.h/.cpp`）：
   - 新增 `pathOfSstStatic` / `pathOfSst`，统一生成 5 位前导零文件名（如 `00000.sst`、`00001.sst`）。
   - 实现 `forceFlushNextImmMemtable()`：
     1. 全程持有 `global_lock_`，保证刷盘与其他结构变更串行化。
     2. 短拿 `tables_ptr_lock_` 读锁二次检查 `imm_memtables`：为空则直接返回；否则取出队尾最老的表 `imm_memtables.back()`（FIFO 先进先出），立刻放读锁。
     3. 若最老冻结表为空（例如手动冻结空表），因 `SSTBuilder::build` 不允许 0-block SST，在写锁内通过 CoW 直接弹出丢弃，不生成空文件。
     4. 在 `tables_ptr_lock_` 之外执行 `memtable->flush(builder)` 与 `builder.build(...)` 完成编码与磁盘写入，期间不阻塞任何并发读写。
     5. 短拿 `tables_ptr_lock_` 写锁做原子 CoW 切换：校验队尾 ID 与 `sstId` 一致并 `pop_back()`，将 `sstId` 头插至 `l0_sstables` 下标 0（最新端），并将 `SSTable` 放入 `sstables` map，最后替换 `state_`。

### 持久化与 `fsync` 讨论（记录至 `TODO.md`）

针对 PostgreSQL 2018 fsyncgate 讨论了当前刷盘的断电安全性：
- 当前 `SSTBuilder::build` 使用 `std::ofstream::flush()` + `close()`，仅将数据刷入内核 Page Cache，未调用 POSIX `fsync()`，也未对父目录 `fsync`。
- 参照 Linux `errseq_t` 机制，不能关掉写文件描述符后再重开新描述符调 `fsync`（否则可能漏报写回错误造成假成功），必须使用同一 `fd` 完成 `open` → `write` → `fsync` → `close`，并配合临时文件原子 `rename` 与 `fsync(dir_fd)`。
- Week 1 先保持轻量实现，已将该改造项作为第 1 条待办写入 `TODO.md`，计划在 Week 2 结合 WAL 与 MANIFEST 崩溃恢复统一落地。

### Task 2：Flush Trigger 与 `MiniLsm` 优雅关闭

1. **`LsmStorageOptions::defaultForWeek1Day6Test()`**（`src/lsmStorageEngine/lsmStorageOptions.h`）：默认 `num_memtable_limit = 2`，`target_sst_size = 2MB`。
2. **`LsmStorageInner::triggerFlush()`**（`src/lsmStorageEngine/lsmStorageInner.cpp`）：短拿 `tables_ptr_lock_` 读锁判断 `imm_memtables.size() >= options_.num_memtable_limit`，放锁后触发 `forceFlushNextImmMemtable()`。
3. **`MiniLsm` 外层封装**（`src/lsmStorageEngine/miniLsm.h/.cpp`）：
   - 持有 `std::shared_ptr<LsmStorageInner>`，对外转发 `open`、`put`、`del`、`get`、`scan`、`close`。
   - 校验 `inner` 非空后启动后台刷盘线程，使用 `std::condition_variable::wait_for(50ms)` 定时触发 `triggerFlush()`；线程内捕获异常防止触发 `std::terminate`。
   - `close()` 置停止标志并 `notify_all()` 立即唤醒后台线程，在 `flush_thread_mutex_` 保护下执行 `join()`，支持重复调用与并发关闭；`~MiniLsm()` 自动调用 `close()`，确保 RAII 析构时线程完全回收。

### Task 3：SST 键范围过滤与 `numActiveIterators`

核查 6 类迭代器（`MemTableIterator`、`SSTableIterator`、`MergeIterator`、`TwoMergeIterator`、`LsmIterator`、`FusedIterator`）均已正确实现 `numActiveIterators()`，随后在 `src/lsmStorageEngine/lsmStorageInner.cpp` 补齐基于 SST `[firstKey, lastKey]` 的范围剪枝：

- **`keyWithin(userKey, tableFirst, tableLast)`**：接入 `get`，目标键落在 `[firstKey, lastKey]` 之外时跳过该 SST，避免无意义的块二分与 `BlockCache` 未命中。
- **`rangeOverlap(userBegin, userEnd, tableFirst, tableLast)`**：接入 `scan`，排除所有 `Included` / `Excluded` / `Unbounded` 边界组合下必然无交集的 SST，以及 `lower > upper` 或同键含开区间的空查询范围，不为其创建 `SSTableIterator`。

### 测试与审查

新增 `test/write_path/day6_write_path_test.cpp`、`day6_write_path_raii_check.cpp` 与 `run_day6_write_path.sh`，接入 `CMakeLists.txt`、`cmake/format_check.cmake`、`cmake/raii_check.cmake` 与 `.clang-tidy`。

- **Day 6 测试覆盖（11 项）**：
  1. `open dir and empty flush`：嵌套目录自动创建、非法路径拒绝、空 `imm_memtables` 刷盘无操作。
  2. `flush order and state transition`：连续冻结 3 张表逐次刷盘，校验 FIFO 顺序、磁盘 `0000x.sst` 重打开、旧扫描视图隔离与全量读一致。
  3. `task1 storage scan` / `task1 storage get`：对齐原教材 Task 1，验证混合 L0 SST（含墓碑与覆写）、冻结表与活跃表的点查和范围扫描。
  4. `flush empty frozen memtable`：验证空冻结表被安全弹出且不生成空 `.sst`。
  5. `concurrent flush freeze and read write`：多线程并发 `put`/`del`、自动冻结、双路竞争 `forceFlushNextImmMemtable` 与持续 `get`/`scan`。
  6. `trigger flush threshold`：验证达到/低于 `num_memtable_limit` 时的触发与跳过。
  7. `task2 auto flush`：对齐原教材 `test_task2_auto_flush`，写入 6000 × 1KB 数据验证后台线程自动落盘至 L0 且数据完整可读。
  8. `mini lsm graceful close`：验证空指针拒绝、并发/重复 `close()` 幂等性以及不显式 `close()` 时的 RAII 析构退出。
  9. `task3 sst filter`：对齐原教材 `test_task3_sst_filter`，10000 键切分 10 张 L0 SST，校验全量、左越界、右越界及中间区间的 `numActiveIterators()` 与扫描结果。
  10. `task3 get filter and boundaries`：通过 `BlockCache::missCount()` 验证 `get` 跳过无关 SST（0 次未命中），验证贴边开闭区间与倒置空区间，以及全量扫描推进中 `numActiveIterators()` 从 3 逐步衰减至 0。
- **全部审查通过**：
  - `./test/write_path/run_day6_write_path.sh`：`format-check`、`raii-check`、ASan/UBSan、Valgrind Memcheck（0 errors / 0 leaks）、TSan 全部通过。
  - `cmake --build build --target modular-test`：Week 1 全部 7 个模块（Day 1 ~ Day 6 + BlockCache）的 ASan/UBSan 与 Valgrind Memcheck 全部通过。
