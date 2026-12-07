# 新版本的Log-Structure-merged-Tree

---

## Day 1

今天完成了单张可写 memtable 的内存路径：跳表、带墓碑的 MemTable，以及只持有这张表的存储引擎。冻结、WAL、SSTable 和压缩还没做。

### SkipList

跳表是有序的内存索引，不认识墓碑，删除就是把节点摘掉。`MAX_LEVEL_NUMBER` 是 15，表示最大层下标；合法下标是 0 到 15。头尾哨兵的最大下标必须是 15，初始化时把 `forward[0]` 到 `forward[15]` 都指向尾节点。节点高度在 0 到 15 之间等概率选取，不使用逐层晋升。

数据节点由 `unique_ptr` 拥有。`forward` 只保存不拥有所有权的后继。拷贝和移动都禁止。

### MemTable

MemTable 包住跳表，加上墓碑和自己的 `mutex`。条目是值和 `isTombstone`。`put` 写入正常值，并覆盖同键的旧值或旧墓碑。`remove` 写入墓碑，不从跳表摘节点；键原来不在表里也要写入，以便挡住更老层的值。`get` 能分清三种结果：没有这个键、正常值、墓碑。`scan` 先清空结果再写入，结果里保留墓碑。

### 单张可写表

`LsmStorageState` 描述当前结构。这一节只有两个属性：表编号，和那张可写 MemTable。构造时编号为 0，表是空的。状态本身不加锁。

`LsmStorageInner` 持有这份状态，并用 `shared_mutex` 保护“当前用的是哪一张表”。`put`、`remove`、`get` 不换表，只拿共享锁，再转给这张 MemTable。MemTable 自己的 `mutex` 继续保护跳表，所以多个线程可以同时进入引擎，对同一张表的修改再排队。以后冻结、换表时才拿独占锁。

### 测试

每个模块都接入同一套三项检查，由 `./test/memTable/run_all_memTable.sh` 顺序执行。某一项失败后继续后面的检查。

- 格式审查：`clang-format` 只检查，不改写。
- RAII 审查：`clang-tidy` 检查所有权和特殊成员函数。
- 模块测试：功能测试编译成两份二进制，一份跑 ASan 和 UBSan，另一份跑 Valgrind Memcheck。MemTable 和 `LsmStorageInner` 另有并发测试。

构建目录 `build/` 不进入版本库。

---

## Day 2

今天让一张可写表在写满后冻结，换上一张空表，并且让 `get` 从新到旧查到冻住的数据。WAL、刷盘、SSTable 和压缩还没做。

### 容量

`capacity` 是这张表的累计写入量，不是现在还占着多少字节。每次 `put` 都加上键和值的大小，覆盖也算。每次 `remove` 都加上键和一条空墓碑的大小。容量只增不减，加到 `size_t` 上限就停在上限。`approximate_size()` 在表自己的锁里读出这个数。

单条上限在跳表节点上：键不超过 4KB，值不超过 1MB，超过就在插入前抛异常，容量不变。整张表的软上限是 `MAX_SIZE`，2MB。写到正好 2MB 也要冻结。触发冻结的那次写入留在旧表上。

### 冻结

冻结只发生在 `put` 和 `remove` 之后。写入后若 `approximate_size()` 还小于 2MB，共享锁随函数结束放开。达到或超过 2MB 时，先放开共享锁，在锁外造好一张空表，再拿同一把 `shared_mutex` 的独占锁。同一把锁不能先握着共享再等独占。

独占锁里再看一次容量。已经换成空表就直接返回，预先造好的那张表随返回销毁，不能把空表再冻一次。仍然满着，才调用 `freezeAndBuildNewMutableMemtable`。这个函数把旧表插到 `immutableMemtables` 的开头，装上调用方传来的新表，并把 `memtableId` 加一。最新冻结的表在下标 0。状态自己不加锁，换指针时调用方已经拿着独占锁。

### 读取

`get` 全程拿着共享锁，先查当前可写表，再从下标 0 往后查冻结表。值和墓碑都算找到，立刻返回。一张表的 `get` 返回后才查下一张，不同时拿两张表的锁。都没有这个键才返回空。

### 测试

冻结测试在 `test/freeze/freeze_test.cpp`，由 `./test/freeze/run_freeze.sh` 顺序执行格式检查、ASan 与 UBSan、Valgrind Memcheck、ThreadSanitizer。某一项失败后继续后面的检查。同一份测试也接进原来的 `modular-test`，`run_all_memTable.sh` 的目标名单没有改。

一次写入按 `sizeof(int) + 1020 = 1024` 字节计，2048 条正好 2MB，冻出一张表。4096 条冻出两张：前面是后写入的 2049 到 4096，后面是 1 到 2048，当前表是空的，编号是 2。`get` 能读到冻住的值；同键后写的值和后写的墓碑挡住旧值。四路并发写满后，可见条数等于写入条数。超长键值被拒绝，并且不会触发冻结。

---

## Day 3

今天给引擎补上范围扫描。单表迭代器复制自己的区间，合并迭代器按从新到旧去重并保留墓碑，`LsmIterator` 再把墓碑跳过。`LsmStorageInner::scan` 把这三层接起来。WAL、刷盘、SSTable 和压缩还没做。

### MemTableIterator

构造时调用这张表的 `scan`，把闭区间 `[start, end]` 复制进自己的 `vector`。墓碑保留。迭代器不保存 `MemTable*`，也不保存跳表节点。拷贝禁止。移动把数据和当前下标一起带走，原对象的下标归零。

`isValid()` 看下标是否还在结果里。`getCurrent()` 返回当前条目的常量引用；下标无效时抛 `std::out_of_range`。`next()` 在无效时直接返回，下标不变。从最后一条再调用 `next()`，函数会返回，但 `isValid()` 已经是 false。

### MergeIterator

调用方按从新到旧传入单表迭代器，下标 0 是最新的表。构造函数里用局部 `priority_queue` 排序。`priority_queue` 本身是大顶堆，比较器让键更小的先出；键相同则下标更小的先出。空迭代器不进堆。

每个键只把最新的一条写入 `mergedEntries`，墓碑也写入。同键的更老条目只前进，不写入。合并过程中耗尽的迭代器留在原下标，合并结束后清空这份工作区。读接口和单表迭代器一样：无效时 `getCurrent()` 抛异常，`next()` 不再移动下标。

### LsmIterator

它只包住已经合并好的 `MergeIterator`，自己不再保存下标。构造时和每次 `next()` 之后调用 `skipTombstones()`，当前条是墓碑就继续前进。调用方看到的都是活记录。`next()` 正常返回不表示后面还有数据。后面全是墓碑，或者已经到末尾时，返回后 `isValid()` 为 false。

### scan

`scan` 先拿共享锁。在锁里为当前可写表建一个 `MemTableIterator`，再按 `immutableMemtables` 从下标 0 往后为每张冻结表各建一个。表的名单在这把共享锁里保持不变。单表复制完成后放开共享锁，再构造 `MergeIterator` 和 `LsmIterator`。`results` 先清空，然后只写入活记录。三个迭代器都在 `scan` 返回前销毁。

同一个键的旧版本在 `MergeIterator` 构造时丢掉。墓碑对调用方消失发生在 `LsmIterator::skipTombstones()`。`get` 仍会把墓碑交回去。`scan` 用同一套从新到旧的顺序，只返回活键。

### 测试

三份测试各自一条脚本，某一项失败后继续后面的检查。`run_all_memTable.sh` 的目标名单没有改。

- `./test/memTableIterator/run_memtable_iterator.sh`：格式、RAII、ASan 与 UBSan、Valgrind、ThreadSanitizer。键 1 到 200 先写成 `apple`，删掉奇数后再扫描 101 到 200，偶数是活值，奇数仍是墓碑。走到末尾后 `getCurrent()` 抛异常，再 `next()` 下标不变。
- `./test/mergeIterator/run_merge_iterator.sh`：格式、RAII、ASan 与 UBSan、Valgrind。四张表从新到旧合并，键 1 到 600。5 的倍数是墓碑，共 120 条；其余按 3 的倍数、2 的倍数、其他键分别保留 `CCC`、`BBB`、`AAA`，各 160 条。
- `./test/scan_temp/run_scan.sh`：上面五项都有，并接进 `modular-test`。键 1 到 3000，值长 2044，其中 2040 个 `a` 加四位键。键占 4 字节，一条 2048 字节，1024 条正好 2MB。冻结后最老的表是 1 到 1024，较新的冻结表是 1025 到 2048，可写表是 2049 到 3000。再删掉 10 的倍数，并把 100 的倍数写成 8 字节的 `Testxxxx`。合并结果里，10 的倍数且不是 100 的倍数是墓碑，100 的倍数是 `Testxxxx`。`LsmIterator` 和 `scan` 都丢掉这 270 条墓碑，留下 2730 条活记录。两路写入和两路扫描同时进行，写入会跨过一次冻结，扫描结果保持有序且没有墓碑。
