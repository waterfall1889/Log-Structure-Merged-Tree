#!/usr/bin/env bash
# MemTableIterator：格式、RAII、ASan/UBSan、Valgrind Memcheck、ThreadSanitizer。
# 某一项失败后继续后面的项。配置或编译失败则停止。
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="${root}/build"

cd "${root}"
if ! cmake -S . -B "${build_dir}"; then
    echo "配置失败，后续测试无法进行"
    exit 1
fi

failed=()

echo "[1/5] format-check"
if cmake --build "${build_dir}" --target format-check; then
    echo "[1/5] format-check 通过"
else
    failed+=("format-check")
    echo "[1/5] format-check 失败，继续后续测试"
fi

echo "[2/5] raii-check"
if cmake --build "${build_dir}" --target raii-check; then
    echo "[2/5] raii-check 通过"
else
    failed+=("raii-check")
    echo "[2/5] raii-check 失败，继续后续测试"
fi

if ! cmake --build "${build_dir}" --target memtable_iterator_modular_test \
    memtable_iterator_modular_test_memcheck memtable_iterator_modular_test_tsan; then
    echo "MemTableIterator 测试编译失败"
    exit 1
fi

asan="${build_dir}/memtable_iterator_modular_test"
memcheck="${build_dir}/memtable_iterator_modular_test_memcheck"
tsan="${build_dir}/memtable_iterator_modular_test_tsan"

echo "[3/5] ASan/UBSan"
if ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:halt_on_error=1 \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    "${asan}"; then
    echo "[3/5] ASan/UBSan 通过"
else
    failed+=("ASan/UBSan")
    echo "[3/5] ASan/UBSan 失败，继续后续测试"
fi

echo "[4/5] Valgrind Memcheck"
if ! command -v valgrind >/dev/null 2>&1; then
    failed+=("Valgrind Memcheck")
    echo "[4/5] 未找到 valgrind。安装：sudo apt install valgrind"
else
    if valgrind --tool=memcheck --leak-check=full --show-leak-kinds=all \
        --errors-for-leak-kinds=definite,indirect,possible --error-exitcode=1 \
        --track-origins=yes "${memcheck}"; then
        echo "[4/5] Valgrind Memcheck 通过"
    else
        failed+=("Valgrind Memcheck")
        echo "[4/5] Valgrind Memcheck 失败"
    fi
fi

echo "[5/5] ThreadSanitizer"
if timeout 180 "${tsan}"; then
    echo "[5/5] ThreadSanitizer 通过"
else
    failed+=("ThreadSanitizer")
    echo "[5/5] ThreadSanitizer 失败"
fi

if ((${#failed[@]} > 0)); then
    echo "失败项：${failed[*]}"
    exit 1
fi

echo "MemTableIterator 测试通过"
