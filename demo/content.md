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

- **键值对的大小约束问题**: `SkipList` 本身不对 Key/Value 长度设置硬上限（仅受内存约束）；受限于磁盘 Block 编码格式中 `uint16_t` 长度字段的 65535 字节限制，超长条目会在后续刷盘进入 `BlockBuilder` / `SSTBuilder` 时被拒绝并报错（详见 3.2 磁盘部分）。

- **对外接口与 Tombstone 删除标记**：与上层存储引擎对外暴露的 `get / put / scan / del` 不同，`SkipList` 本身仅提供核心接口 **`insert`、`get`、`scan`**（以及 `size`、`empty`、`clear`），**刻意不提供物理删除接口**。在 LSM-Tree 架构下，若直接从内存跳表中移除节点，查询请求会穿透到更老的内存表或磁盘 SSTable，导致已删除的旧数据重新“复活”。因此，删除操作采用写入 **Tombstone（删除墓碑）** 的方式实现：以上层调用 `insert(key, {})` 写入空字节序列作为删除标记（若键已存在则原地覆写为空值）。相应地，`get` 返回 `std::optional<std::vector<uint8_t>>`，通过 `std::nullopt`（键不存在）与“包含空 `vector` 的 `optional`”（命中墓碑）严格区分两种语义；`scan` 也会将墓碑原样保留在返回结果中，交由上层屏蔽更老版本。

- **完备的开闭区间扫描（`Bound`）**：`scan(const Bound& lower, const Bound& upper)` 基于 `Unbounded`（无界）、`Included`（闭区间）、`Excluded`（开区间）三种边界类型，完整覆盖 9 种上下界组合。扫描时先通过 `lowerBound` 定位第 0 层起始节点（当下界为开区间且恰好命中下界键时再前进一步），随后沿 `forward[0]` 顺序收集条目直至越过上界；对于倒置区间或空区间会自然返回空结果
。
- **集中式 RAII 内存管理**：跳表通过 `std::vector<std::unique_ptr<Node>> nodes_` 集中拥有所有数据节点（`head_`、`tail_` 同样由 `std::unique_ptr<Node>` 持有），而各层的 `forward` 指针数组仅保存非拥有的裸指针 `Node*`。这一设计既符合现代 C++ RAII 规范、确保无内存泄漏，又避免了传统链表使用链式 `std::unique_ptr` 时在数据量较大情况下因递归析构导致的栈溢出风险。

#### 3.1.2 内存表(memTable)

底层的SkipList会进行封装，封装之后就是memory内的存储单元：内存表(MemTable)

![内存表示意图](./pic/memTable.png)

内存表核心的几个部分：
- **ID**: 每个MemTable唯一的ID
- **approximate_size**: 当前的预计大小
- **rw_mutex_**: 每个memTable的自己的锁（mutable shared_mutex）
- **table**: 底层存储的跳表 

#### 3.1.3 状态快照与写时复制（CoW）

#### 3.1.4 内存表冻结与刷盘衔接（Freeze & Flush Trigger）

#### 3.1.5 内存表迭代器与多路归并（MemTableIterator & MergeIterator）

### 3.2 磁盘部分

### 3.3 多版本并发控制(MVCC)部分