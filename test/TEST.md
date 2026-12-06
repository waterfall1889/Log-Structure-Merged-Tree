# 测试说明

在仓库根目录执行：

```bash
./test/memTable/run_all_memTable.sh
```

脚本按自己的路径定位仓库根目录，配置 `build/`，然后按顺序运行 `format-check`、`raii-check`、`modular-test`。每一项打印 `[当前/总数]`。某一项失败后继续后面的检查，最后汇总失败项，并以非零状态退出。配置 `build/` 失败则停止。

这三项不进入默认构建。也可以在仓库根目录单独运行：

```bash
cmake -S . -B build
cmake --build build --target format-check
cmake --build build --target raii-check
cmake --build build --target modular-test
```

## 范式

每个模块都接入这同一项三项目标。`test/memTable/run_all_memTable.sh` 的目标名单保持这三项，新模块不在脚本里另加名字。

### 格式审查 `format-check`

用 `clang-format --dry-run --Werror` 检查，不改写源文件。模块的头文件、实现，以及它的 RAII 实例和模块测试，都列入 `cmake/format_check.cmake`。

### RAII 审查 `raii-check`

用 `clang-tidy` 检查所有权、`new`/`delete` 和特殊成员函数，不改写源文件。在 `test/memTable/RAII_Check/` 放一个只做显式实例化的翻译单元：包含模块的 `.cpp`，再写 `template class`。实例目标设为 `EXCLUDE_FROM_ALL`，只在这个检查里编译。非拥有指针保持原样，不改成智能指针。

### 模块测试 `modular-test`

功能测试放在 `test/memTable/Modular_Test/`。同一份测试编译成两份二进制，不能合并：

- ASan + UBSan：`-fsanitize=address,undefined`
- Valgrind Memcheck：`-g -O1`，不带 sanitizer

Memcheck 使用 `--leak-check=full`，发现泄漏时退出码为 1。需要线程安全的模块，在功能测试里用多线程覆盖锁，并链接 `Threads::Threads`。一份二进制失败后，其余二进制继续跑，最后由该目标统一报失败。

模板的实现放在 `.cpp` 时，RAII 实例和模块测试都通过 `#include` 这个 `.cpp` 来实例化。

## 当前模块

| 模块 | 格式审查 | RAII 实例 | 模块测试 |
| --- | --- | --- | --- |
| SkipList | `src/skiplist` | `test/memTable/RAII_Check/skiplist_raii_check.cpp` | `test/memTable/Modular_Test/skiplist_test.cpp`：功能 + 内存 |
| MemTable | `src/memTable` | `test/memTable/RAII_Check/memtable_raii_check.cpp` | `test/memTable/Modular_Test/memtable_test.cpp`：功能 + 内存 + 锁 |
| LsmStorageState | `src/lsmStorageEngine/lsmStorageState.h` | `test/memTable/RAII_Check/lsm_storage_state_raii_check.cpp` | `test/memTable/Modular_Test/lsm_storage_state_test.cpp`：功能 + 内存 |
| LsmStorageInner | `src/lsmStorageEngine/lsmStorageInner.h`、`lsmStorageInner.cpp` | `test/memTable/RAII_Check/lsm_storage_inner_raii_check.cpp` | `test/memTable/Modular_Test/lsm_storage_inner_test.cpp`：功能 + 内存 + 锁 |

## 新增模块

1. 把头文件、实现和两份测试加入 `cmake/format_check.cmake`。
2. 在 `test/memTable/RAII_Check/` 增加实例化文件，接入 `CMakeLists.txt` 和 `cmake/raii_check.cmake`。`.clang-tidy` 的 `HeaderFilterRegex` 要能匹配该模块。
3. 在 `test/memTable/Modular_Test/` 写功能测试。在 `CMakeLists.txt` 增加 sanitizer 与 memcheck 两份可执行文件，并把路径传给 `cmake/modular_test.cmake`。需要锁时加上并发测试。
4. 不要改 `test/memTable/run_all_memTable.sh` 的 `targets`。
