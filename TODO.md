# TODO

## 1. 持久化与防 `fsync` 假成功（计划在 Week 2 补齐）

### 现状与问题
- 当前 `SSTBuilder::build`（`src/sst/sstBuilder.cpp`）使用 `std::ofstream::write` + `flush()` + `close()` 写盘。
- `std::ofstream::flush()` 仅将用户态缓冲区写入操作系统内核的 Page Cache，**并未调用 `fsync()`**，若发生系统宕机或断电，可能出现 SST 文件数据丢失、截断或目录项未持久化。
- 参考 PostgreSQL 2018 fsyncgate 教训及 Linux `errseq_t` 机制：若先关闭写文件描述符 `fd1` 再重新打开 `fd2` 调用 `fsync(fd2)`，在两次操作间隙发生的异步写回错误可能无法被 `fd2` 感知，导致 `fsync` 返回假成功。

### Week 2 改造计划（结合 WAL / MANIFEST 崩溃恢复统一实现）
1. **同 `fd` 落盘与原子替换**：
   - 使用 RAII 封装的 POSIX 文件描述符（`ScopedFd`），按顺序写入临时文件（如 `00005.sst.tmp`）：`open` → 循环写满全部字节（处理 partial write 与 `EINTR`）→ **在同一 `fd` 上调用 `fsync(fd)`** → `close(fd)`。
   - 校验成功后调用 `rename` 原子替换为正式文件名（如 `00005.sst`），避免断电残留半成品 SST。
2. **父目录持久化**：
   - 在 `rename` 之后打开数据库目录并调用 `fsync(dir_fd)`，确保目录项本身落盘。
3. **错误处理原则（防 fsyncgate）**：
   - 在 `fsync` 与 `rename` 全部成功之前，绝不通过 `tables_ptr_lock_` 更新 `state_`（不提前移除 `imm_memtable` 或回收 WAL）。
   - 绝不对写失败或 `fsync` 失败的同一 `fd` 重试 `fsync`；失败时清理临时文件并上报错误（后续结合后台线程引入致命 I/O 错误状态/只读保护）。
4. **统一应用范围**：
   - 将同一套落盘原语应用到 SST 写入、WAL 追加刷盘与 MANIFEST 更新。
