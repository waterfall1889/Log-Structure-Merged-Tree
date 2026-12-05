cmake_minimum_required(VERSION 3.20)
project(LogStructureMergedTree LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 只为 RAII 审查提供一个可编译的实例，不进入默认构建。
add_library(skiplist_raii_check OBJECT test/RAII_Check/skiplist_raii_check.cpp)
target_include_directories(skiplist_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
set_target_properties(skiplist_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

# 模块测试：ASan/UBSan 与 Valgrind 必须使用不同的二进制，二者不能同时加载。
add_executable(skiplist_modular_test test/Modular_Test/skiplist_test.cpp)
target_include_directories(skiplist_modular_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
target_compile_options(skiplist_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(skiplist_modular_test PRIVATE -fsanitize=address,undefined)

add_executable(skiplist_modular_test_memcheck test/Modular_Test/skiplist_test.cpp)
target_include_directories(skiplist_modular_test_memcheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
target_compile_options(skiplist_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

find_program(VALGRIND_EXE NAMES valgrind)

add_custom_target(modular-test
    COMMAND ${CMAKE_COMMAND}
        -DTEST_SANITIZER=$<TARGET_FILE:skiplist_modular_test>
        -DTEST_MEMCHECK=$<TARGET_FILE:skiplist_modular_test_memcheck>
        -DVALGRIND=${VALGRIND_EXE}
        -P ${CMAKE_SOURCE_DIR}/cmake/modular_test.cmake
    DEPENDS skiplist_modular_test skiplist_modular_test_memcheck
    COMMENT "模块测试：ASan + UBSan + Valgrind Memcheck"
    VERBATIM
)

find_program(CLANG_FORMAT_EXE NAMES clang-format)
find_program(CLANG_TIDY_EXE NAMES clang-tidy)

add_custom_target(format-check
    COMMAND ${CMAKE_COMMAND}
        -DCLANG_FORMAT=${CLANG_FORMAT_EXE}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_SOURCE_DIR}/cmake/format_check.cmake
    COMMENT "格式审查"
    VERBATIM
)

add_custom_target(raii-check
    COMMAND ${CMAKE_COMMAND}
        -DCLANG_TIDY=${CLANG_TIDY_EXE}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -DBINARY_DIR=${CMAKE_BINARY_DIR}
        -P ${CMAKE_SOURCE_DIR}/cmake/raii_check.cmake
    DEPENDS skiplist_raii_check
    COMMENT "RAII 审查"
    VERBATIM
)
