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
