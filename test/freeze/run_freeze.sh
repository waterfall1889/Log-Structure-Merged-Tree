#!/usr/bin/env bash
# 冻结测试：风格检查、ASan/UBSan、Valgrind Memcheck。某一项失败后继续后面的项。
# 配置或编译失败则停止。
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="${root}/build"

cd "${root}"
if ! cmake -S . -B "${build_dir}"; then
    echo "配置失败，后续测试无法进行"
    exit 1
fi

failed=()

echo "[1/3] format-check"
if cmake --build "${build_dir}" --target format-check; then
    echo "[1/3] format-check 通过"
else
    failed+=("format-check")
    echo "[1/3] format-check 失败，继续后续测试"
fi

if ! cmake --build "${build_dir}" --target freeze_modular_test freeze_modular_test_memcheck; then
    echo "冻结测试编译失败"
    exit 1
fi

asan="${build_dir}/freeze_modular_test"
memcheck="${build_dir}/freeze_modular_test_memcheck"

echo "[2/3] ASan/UBSan"
if ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:halt_on_error=1 \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    "${asan}"; then
    echo "[2/3] ASan/UBSan 通过"
else
    failed+=("ASan/UBSan")
    echo "[2/3] ASan/UBSan 失败，继续后续测试"
fi

echo "[3/3] Valgrind Memcheck"
if ! command -v valgrind >/dev/null 2>&1; then
    failed+=("Valgrind Memcheck")
    echo "[3/3] 未找到 valgrind。安装：sudo apt install valgrind"
else
    if valgrind --tool=memcheck --leak-check=full --show-leak-kinds=all \
        --errors-for-leak-kinds=definite,indirect,possible --error-exitcode=1 \
        --track-origins=yes "${memcheck}"; then
        echo "[3/3] Valgrind Memcheck 通过"
    else
        failed+=("Valgrind Memcheck")
        echo "[3/3] Valgrind Memcheck 失败"
    fi
fi

if ((${#failed[@]} > 0)); then
    echo "失败项：${failed[*]}"
    exit 1
fi

echo "冻结测试通过"
