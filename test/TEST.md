# 测试说明
---
模块测试：
cd /home/akhmatova/works/Log-Structure-Merged-Tree
cmake -S . -B build
cmake --build build --target format-check
cmake --build build --target raii-check
cmake --build build --target modular-test