# 日志结构合并树(Log-Structure-Merged Tree)

## 1 项目概况

此项目是一个基于 C++ 20 完成的键值对存储引擎项目。项目最早来源于上海交通大学的高级数据结构(SE2322)课程的课程作业。后续在[skyzh](https://github.com/skyzh)等开发者完成的项目[MiniLSM](https://github.com/skyzh/mini-lsm)的引导下完成了全面的重构，在此向**成功的迟先生**和其他的社区开发者表示衷心的感谢。

## 2 日志结构合并树的基本情况

日志结构合并树(Log-Structure-Merged Tree) 最早在1996年被Patrick O'Neil、Edward Cheng、Dieter Gawlick 和 Elizabeth O'Neil等人提出。简单来说，LSM-Tree 的核心思想是利用内存缓冲与磁盘顺序写来规避传统 B+ Tree 在高并发写入场景下面临的随机 I/O 瓶颈。 所有写入操作（插入、更新、删除）均以追加写的方式先行落盘或写入内存，随后在后台通过多路归并逐步将底层有序组件（SSTable）合并，本质上是在写放大（Write Amplification）、读放大（Read Amplification）和空间放大（Space Amplification）三者之间寻找工程上的最优权衡。

## 3 项目的具体实现与详细设计

### 3.1 内存表部分

#### 3.1.1 跳表(SkipList)

本项目内存层的底层有序数据结构选用跳表（`SkipList`，见 `src/skiplist/skiplist.h` 与 `src/skiplist/skiplist.cpp`）。相较于红黑树（需要复杂的旋转与颜色重平衡）和内存 B+ 树（需要节点分裂与合并），跳表在实现复杂度与维护性上具有明显优势，同时能够提供 `O(log N)` 的期望查找与插入时间复杂度，并且天然支持基于 Key 范围的高效区间查询：先以 `O(log N)` 定位下界所在位置，再沿最底层有序链表线性向后扫描 `K` 个元素即可，整体复杂度为 `O(log N + K)`。

![跳表结构示意图](./pic/skiplist.png)

具体实现中的核心设计如下：

- **头尾哨兵与层级设计**：跳表采用不存储业务数据的头尾哨兵节点（`head_`、`tail_`）以统一边界判断，避免遍历时的空指针特判。头尾节点的层级固定为最大高度（本项目 `kMaxLevel = 15`，层级下标为 `0..15`，共 16 层），初始时 `head_` 的每一层后继均指向 `tail_`。实际检索并不固定从第 15 层开始，而是从动态维护的当前最高层 `max_level_`（初始为 `0`）向下搜索，以跳过尚未使用的空层。

![节点层级生长示意图](./pic/nodeGrowth.png)

- **逐层跳跃定位与随机层高**：插入和查找借鉴了二分查找的思想，采用自顶向下的逐层跳跃检索——从 `max_level_` 开始在当前层向右推进，直到后继节点的键大于等于目标键后下降一层，并在插入过程中通过 `update[level]` 记录各层前驱节点，直至落到第 0 层确定位置。若目标键已存在，则直接原地覆写其 `value`（不产生重复节点）；若为新键，则通过 `p = 0.5` 的几何分布（循环抛硬币）一次性随机确定该节点的最高层级下标（上限为 `kMaxLevel = 15`），而不采用事后逐层分裂生长的策略。

![字节流的抽象](./pic/BytesArray.png)

- **字节流抽象**：底层的 `SkipList` 不与 `int`、`uint`、`std::string`、`float`、`double` 等任何的具体上层类型耦合，键值统一抽象为原始字节序列（接口参数使用 `std::span<const uint8_t>`，内部以 `std::vector<uint8_t>` 存储），统一按无符号字节字典序（`compareKeys`）比较；上层业务类型只需序列化为字节流即可存入（若需额外的规则排序，由上层的使用者做保序编码）。

- **键值对的大小约束问题**: `SkipList` 本身不对 Key/Value 长度设置硬上限（仅受内存约束）；受限于磁盘 Block 编码格式中 `uint16_t` 长度字段的 65535 字节限制，超长条目会在后续刷盘进入 `BlockBuilder` / `SSTBuilder` 时被拒绝并报错。

- **对外接口与 Tombstone 删除标记**：与上层存储引擎对外暴露的 `get / put / scan / del` 不同，`SkipList` 本身仅提供核心接口 **`insert`、`get`、`scan`**（以及 `size`、`empty`、`clear`），**刻意不提供物理删除接口**。在 LSM-Tree 架构下，若直接从内存跳表中移除节点，查询请求会穿透到更老的内存表或磁盘 SSTable，导致已删除的旧数据重新“复活”。因此，删除操作采用写入 **Tombstone（删除墓碑）** 的方式实现：以上层调用 `insert(key, {})` 写入空字节序列作为删除标记（若键已存在则原地覆写为空值）。相应地，`get` 返回 `std::optional<std::vector<uint8_t>>`，通过 `std::nullopt`（键不存在）与“包含空 `vector` 的 `optional`”（命中墓碑）严格区分两种语义；`scan` 也会将墓碑原样保留在返回结果中，交由上层屏蔽更老版本。

- **完备的开闭区间扫描（`Bound`）**：`scan(const Bound& lower, const Bound& upper)` 基于 `Unbounded`（无界）、`Included`（闭区间）、`Excluded`（开区间）三种边界类型，完整覆盖 9 种上下界组合。扫描时先通过 `lowerBound` 定位第 0 层起始节点（当下界为开区间且恰好命中下界键时再前进一步），随后沿 `forward[0]` 顺序收集条目直至越过上界；对于倒置区间或空区间会自然返回空结果。
- **集中式 RAII 内存管理**：跳表通过 `std::vector<std::unique_ptr<Node>> nodes_` 集中拥有所有数据节点（`head_`、`tail_` 同样由 `std::unique_ptr<Node>` 持有），而各层的 `forward` 指针数组仅保存非拥有的裸指针 `Node*`。这一设计既符合现代 C++ RAII 规范、确保无内存泄漏，又避免了传统链表使用链式 `std::unique_ptr` 时在数据量较大情况下因递归析构导致的栈溢出风险。

#### 3.1.2 内存表(MemTable)

底层的SkipList会进行封装，封装之后就是memory内的存储单元：内存表(MemTable)

![内存表示意图](./pic/memTable.png)

内存表核心的几个部分：
- **id_**: 每个MemTable唯一的ID, 使用`uint32_t`。它不仅唯一标识每张内存表（初始活跃表为 0，后续由 nextSstId() 递增分配），刷盘后还会直接复用为对应 SSTable 的编号（如 00001.sst）。

- **approximate_size_**: 表示当前的近似大小，使用`std::atomic<std::size_t>`，只增不减（覆写与写入墓碑都会累加 `key.size() + value.size()`，这个指标用来判断实际的写入任务强度），内部用 CAS 循环做饱和加法防溢出，供外层以 `memory_order_relaxed` 无锁读取并判断是否触发冻结。近似大小的阈值是`2 MiB`（`2 * 1024 * 1024` 字节，软阈值，先写后检）。

- **rw_mutex_**: 每个MemTable自己的锁（`mutable std::shared_mutex`，修饰为 `mutable` 是为了允许 `const` 只读成员函数在内部加锁）。这实际上是一个读写锁，对于读操作（`get`、`scan`、`flush` 拷贝阶段及 `isEmpty`）会拿取共享锁，允许并发的读操作；对于写操作（`put`，包含上层 `del` 写入空值墓碑）会拿取独占锁，保证一个时刻只能有一个线程写入一张MemTable。

- **map_**: 底层存储实际数据的跳表

对于一个MemTable而言，有且只有两种状态：可更改（mutable）和不可更改（immutable）。

![内存表序列示意图](./pic/memTables_Array.png)

一个Log-Structure-Merged Tree系统内，最多只能有一张MemTable处于未冻结的可修改状态。而immutable MemTable可以有很多张。本项目的软阈值上限是50，即后台线程定期检查，若发现内存区的immutable MemTable数量达到50张及以上（不含当前活跃的mutable MemTable），会将时间上最早的一张immutable MemTable进行刷盘。每次刷盘仅仅允许对一张immutable MemTable操作。

#### 3.1.3 状态快照与 CoW 设计（LsmStorageState）

#### 3.1.4 系统的锁（Locks in the System）

在讲述后续的具体操作之前，我们必须先明确整个系统内设计的三个重要的锁。

#### 3.1.5 系统内的迭代器（Iterators in the System）

我们在此节说明系统内的几种迭代器设计。

#### 3.1.6 系统级别的插入和删除（Put & Delete on System Level）

#### 3.1.7 系统级别的查找和扫描（Get & Scan on System Level）

#### 3.1.8 冻结内存表（Freeze MemTable）

#### 3.1.9 刷盘（Flush）

### 3.2 磁盘部分

#### 3.2.1 数据块（Block）

// 包括更新后的设计（Day7）

#### 3.2.2 布隆过滤器（Bloom Filter）

这一节我们介绍布隆过滤器，这是SSTable优化设计的一个基础数据结构。

![布隆过滤器示意图](./pic/BloomFilter.png)

当某一个数据容器内含有大量的数据时，我们如何可以快速获得某个元素是否存在的信息？BloomFilter巧妙利用了随机访问的高效性。其核心是一个可以高效率随机访问的数组，以及若干个哈希函数。这些哈希函数应尽量相互独立且输出分布均匀。

当插入某一个Key时，我们对于Key进行这些哈希函数的依次运算，得到一个偏移量，然后令数组中的对应偏移量的位置被占据（如果已经被占据，那么保持被占据）。布隆过滤器只能插入，不能删除。

比如，在上图的案例中，我们的数组长度是9，哈希函数的数量是2。

| Key | Hash1 运算得到的偏移量 | Hash2 运算得到的偏移量 | 操作 |
| --- | -------------------- | --------------------- | ---- |
| Key I | 0 | 4 | 将 `Filter[0]`、`Filter[4]` 设定为被填充 |
| Key II | 8 | 2 | 将 `Filter[8]`、`Filter[2]` 设定为被填充 |
| Key III | 2 | 6 | 将 `Filter[2]`、`Filter[6]` 设定为被填充 |

当需要在容器中查找是否存在某个 Key 时，我们只需要对 Key 做哈希运算。

![布隆过滤器阴性](./pic/BloomFilter2.png)

比如图中的Key IV，哈希运算结果偏移量是5和8，而`Filter[5]`并没有被占据，因此可以断定Key IV一定不存在在容器中。

但是，如果对应的哈希运算得到的偏移量对应的位置均被占据，我们并不能断定该 Key 一定在容器中。这即是布隆过滤器的假阳性结果。

![布隆过滤器假阳性](./pic/BloomFilter3.png)

比如图中的Key V，哈希运算结果偏移量是0和2，`Filter[0]`和`Filter[2]`全部被占据，但是事实上我们从未插入过 Key V。因此布隆过滤器筛查认定存在不一定是真的存在，必须再去数据容器中排查。

布隆过滤器的假阳性率是一个重要指标。传统的布隆过滤器，其假阳性率近似计算公式如下：

$$
p \approx \left(1 - e^{-\frac{kn}{m}}\right)^k
$$

其中各参数含义如下：

- `p`：假阳性率（False Positive Rate），即未插入集合的 Key 被误判为“可能存在”的概率；
- `m`：位数组（Bit Array）的总比特数；
- `n`：已插入布隆过滤器的 Key 总数；
- `k`：哈希函数（位探测）的数量；
- `e`：自然常数（约 `2.71828`）。

在给定目标假阳性率 `p` 的前提下，可以进一步推导出理论最优的**每键比特数**（`m / n`）和**最优探测次数**（`k`）：

$$
\frac{m}{n} = -\frac{\ln p}{(\ln 2)^2}, \qquad k = \frac{m}{n}\ln 2 \approx 0.693 \cdot \frac{m}{n}
$$

本项目中（见 `src/sst/bloom.h`、`src/sst/bloom.cpp`），为了在内存占用与查询过滤效率之间取得平衡，布隆过滤器的具体参数与工程技巧如下：

- **目标假阳性率与默认参数**：在构建 SSTable（`SSTBuilder::build`）时，默认将目标假阳性率设为 **`0.01`（1%）**。代入上式并向上取整，得到每个 Key 分配 **`bitsPerKey = 10` bits**；探测次数按 `clamp(floor(bitsPerKey * 0.69), 1, 30)` 计算，默认 **`k = 6`**（以 `uint8_t` 存储）。
- **动态位数组与最小保底长度**：位数组使用 `std::vector<uint8_t> filter_` 按字节紧凑打包（第 `idx` 位对应 `filter_[idx / 8]` 的第 `idx % 8` 位）。数组长度并非写死，而是根据当前 SST 内的 Key 数量动态计算：`nbits = max(n * bitsPerKey, 64)`，再向上按字节（8 bits）对齐——保底 64 bits（8 字节），避免 Key 数量极少时过滤器退化。
- **确定性哈希（`MurmurHash3_x86_32`）**：底层采用固定种子（`0xbc9f1d34`）的 32 位 `MurmurHash3` 计算 Key 哈希，而不使用 `std::hash`，以保证 SST 写盘与后续重启读盘时的哈希结果严格一致。
- **Double Hashing（双哈希）技巧**：并未真正执行 `k` 个独立哈希函数，而是对 Key 只计算 **1 次** 32 位哈希 `h`，再将其循环左移 15 位得到步长 `delta = rotl32(h, 15)`，通过迭代 `h += delta`、取 `h % nbits` 依次完成 `k` 次探测，显著降低计算开销。
- **单次哈希跨表复用**：在点查（`LsmStorageInner::get`）遍历多层 L0 SST 时，引擎只对目标 Key 计算 **1 次** `Bloom::hashKey(key)`，并将该 32 位哈希值复用于每张 SST 的 `mayContainHash()` 检查，避免重复计算。
- **紧凑编码与 SST 布局**：布隆过滤器按 `[filter_ 字节数组 | k_ (1 字节)]` 序列化，写入 SST 文件的 Meta Block 之后，并通过文件末尾的 `bloom_offset` 定位，供打开 SST 时直接载入内存以快速过滤无效磁盘读。

#### 3.2.3 磁盘表（SSTable）

### 3.3 多版本并发控制(MVCC)部分