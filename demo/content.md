# 日志结构合并树(Log-Structure-Merged Tree)

## 1 项目概况

此项目是一个基于 C++ 20 完成的键值对存储引擎项目。项目最早来源于上海交通大学的高级数据结构(SE2322)课程的课程作业。后续在[skyzh](https://github.com/skyzh)等开发者完成的项目[MiniLSM](https://github.com/skyzh/mini-lsm)的引导下完成了全面的重构，在此向**成功的迟先生**和其他的社区开发者表示衷心的感谢。

## 2 日志结构合并树的基本情况

日志结构合并树(Log-Structure-Merged Tree) 最早在1996年被Patrick O'Neil、Edward Cheng、Dieter Gawlick 和 Elizabeth O'Neil等人提出。简单来说，LSM-Tree 的核心思想是利用内存缓冲与磁盘顺序写来规避传统 B+ Tree 在高并发写入场景下面临的随机 I/O 瓶颈。 所有写入操作（插入、更新、删除）均以追加写的方式先行落盘或写入内存，随后在后台通过多路归并逐步将底层有序组件（SSTable）合并，本质上是在写放大（Write Amplification）、读放大（Read Amplification）和空间放大（Space Amplification）三者之间寻找工程上的最优权衡。

## 3 项目的具体实现与详细设计

### 3.1 内存表部分

#### 3.1.1 跳表(SkipList)

#### 3.1.2 内存表(memTable)

#### 3.1.3 

### 3.2 磁盘部分

### 3.3 多版本并发控制(MVCC)部分