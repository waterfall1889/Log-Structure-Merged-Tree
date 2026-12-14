#!/usr/bin/env bash
set -u
cd "$(dirname "$0")/../.."
BUILD="${PWD}/build"
cmake -S . -B "${BUILD}"
status=0
step() {
    echo "==> $1"
    if ! "${@:2}"; then
        echo "FAILED: $1"
        status=1
    fi
}
step format cmake --build "${BUILD}" --target format-check
step raii cmake --build "${BUILD}" --target raii-check
step asan-build cmake --build "${BUILD}" --target day2_merge_iterator_test
step asan "${BUILD}/day2_merge_iterator_test"
step memcheck-build cmake --build "${BUILD}" --target day2_merge_iterator_test_memcheck
if command -v valgrind >/dev/null 2>&1; then
    step valgrind valgrind --tool=memcheck --leak-check=full --show-leak-kinds=all \
        --errors-for-leak-kinds=definite,indirect,possible --error-exitcode=1 \
        --track-origins=yes "${BUILD}/day2_merge_iterator_test_memcheck"
else
    echo "FAILED: valgrind missing"
    status=1
fi
step tsan-build cmake --build "${BUILD}" --target day2_merge_iterator_test_tsan
step tsan "${BUILD}/day2_merge_iterator_test_tsan"
exit "${status}"
