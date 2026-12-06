#!/usr/bin/env bash
# 总测试。固定下面三项，新模块接入这三个目标，不在这里追加目标名。
# 单项失败后继续后续目标，最后汇总并以非零状态退出。
# 配置失败则停止，因为后面的目标都依赖 build/。
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="${root}/build"

# format-check：clang-format 只检查、不改写。
# raii-check：clang-tidy 检查所有权，不改写。
# modular-test：功能，加上分开的 ASan/UBSan 与 Valgrind Memcheck；需要锁的模块含并发。
targets=(
    format-check
    raii-check
    modular-test
)

cd "${root}"
if ! cmake -S . -B "${build_dir}"; then
    echo "配置失败，后续测试无法进行"
    exit 1
fi

total="${#targets[@]}"
passed=0
failed=()
index=0

for target in "${targets[@]}"; do
    index=$((index + 1))
    echo "[${index}/${total}] ${target}"
    if cmake --build "${build_dir}" --target "${target}"; then
        passed=$((passed + 1))
        echo "[${index}/${total}] ${target} 通过"
    else
        failed+=("${target}")
        echo "[${index}/${total}] ${target} 失败，继续后续测试"
    fi
done

echo "完成 ${total}/${total}，通过 ${passed}，失败 ${#failed[@]}"
if ((${#failed[@]} > 0)); then
    echo "失败项：${failed[*]}"
    exit 1
fi

echo "全部测试通过"
