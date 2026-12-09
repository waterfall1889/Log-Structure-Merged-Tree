cmake_minimum_required(VERSION 3.20)
project(LogStructureMergedTree LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Threads REQUIRED)

# 只为 RAII 审查提供一个可编译的实例，不进入默认构建。
add_library(skiplist_raii_check OBJECT test/memTable/RAII_Check/skiplist_raii_check.cpp)
target_include_directories(skiplist_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
set_target_properties(skiplist_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(memtable_raii_check OBJECT test/memTable/RAII_Check/memtable_raii_check.cpp)
target_include_directories(memtable_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(memtable_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(lsm_storage_state_raii_check OBJECT test/memTable/RAII_Check/lsm_storage_state_raii_check.cpp)
target_include_directories(lsm_storage_state_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(lsm_storage_state_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(lsm_storage_inner_raii_check OBJECT test/memTable/RAII_Check/lsm_storage_inner_raii_check.cpp)
target_include_directories(lsm_storage_inner_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(lsm_storage_inner_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(memtable_iterator_raii_check OBJECT
    test/memTableIterator/memtable_iterator_raii_check.cpp)
target_include_directories(memtable_iterator_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(memtable_iterator_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(merge_iterator_raii_check OBJECT test/mergeIterator/merge_iterator_raii_check.cpp)
target_include_directories(merge_iterator_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(merge_iterator_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(scan_raii_check OBJECT test/scan_temp/scan_raii_check.cpp)
target_include_directories(scan_raii_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
)
set_target_properties(scan_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(block_raii_check OBJECT test/block/block_raii_check.cpp)
target_include_directories(block_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(block_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(sst_raii_check OBJECT test/sst/sst_raii_check.cpp)
target_include_directories(sst_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(sst_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

# 模块测试：ASan/UBSan 与 Valgrind 必须使用不同的二进制，二者不能同时加载。
add_executable(skiplist_modular_test test/memTable/Modular_Test/skiplist_test.cpp)
target_include_directories(skiplist_modular_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
target_compile_options(skiplist_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(skiplist_modular_test PRIVATE -fsanitize=address,undefined)

add_executable(skiplist_modular_test_memcheck test/memTable/Modular_Test/skiplist_test.cpp)
target_include_directories(skiplist_modular_test_memcheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist)
target_compile_options(skiplist_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_memtable_modular_test target_name)
    add_executable(${target_name} test/memTable/Modular_Test/memtable_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

add_memtable_modular_test(memtable_modular_test)
target_compile_options(memtable_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(memtable_modular_test PRIVATE -fsanitize=address,undefined)

add_memtable_modular_test(memtable_modular_test_memcheck)
target_compile_options(memtable_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_lsm_storage_state_modular_test target_name)
    add_executable(${target_name} test/memTable/Modular_Test/lsm_storage_state_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
endfunction()

add_lsm_storage_state_modular_test(lsm_storage_state_modular_test)
target_compile_options(lsm_storage_state_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(lsm_storage_state_modular_test PRIVATE -fsanitize=address,undefined)

add_lsm_storage_state_modular_test(lsm_storage_state_modular_test_memcheck)
target_compile_options(lsm_storage_state_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_lsm_storage_inner_modular_test target_name)
    add_executable(${target_name} test/memTable/Modular_Test/lsm_storage_inner_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

add_lsm_storage_inner_modular_test(lsm_storage_inner_modular_test)
target_compile_options(lsm_storage_inner_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(lsm_storage_inner_modular_test PRIVATE -fsanitize=address,undefined)

add_lsm_storage_inner_modular_test(lsm_storage_inner_modular_test_memcheck)
target_compile_options(lsm_storage_inner_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_freeze_modular_test target_name)
    add_executable(${target_name} test/freeze/freeze_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

add_freeze_modular_test(freeze_modular_test)
target_compile_options(freeze_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(freeze_modular_test PRIVATE -fsanitize=address,undefined)

add_freeze_modular_test(freeze_modular_test_memcheck)
target_compile_options(freeze_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

add_freeze_modular_test(freeze_modular_test_tsan)
target_compile_options(freeze_modular_test_tsan PRIVATE
    -fsanitize=thread
    -fno-omit-frame-pointer
    -g
    -O1
)
target_link_options(freeze_modular_test_tsan PRIVATE -fsanitize=thread)

function(add_memtable_iterator_modular_test target_name)
    add_executable(${target_name} test/memTableIterator/memtable_iterator_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

add_memtable_iterator_modular_test(memtable_iterator_modular_test)
target_compile_options(memtable_iterator_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(memtable_iterator_modular_test PRIVATE -fsanitize=address,undefined)

add_memtable_iterator_modular_test(memtable_iterator_modular_test_memcheck)
target_compile_options(memtable_iterator_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

add_memtable_iterator_modular_test(memtable_iterator_modular_test_tsan)
target_compile_options(memtable_iterator_modular_test_tsan PRIVATE
    -fsanitize=thread
    -fno-omit-frame-pointer
    -g
    -O1
)
target_link_options(memtable_iterator_modular_test_tsan PRIVATE -fsanitize=thread)

function(add_merge_iterator_modular_test target_name)
    add_executable(${target_name} test/mergeIterator/merge_iterator_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
endfunction()

add_merge_iterator_modular_test(merge_iterator_modular_test)
target_compile_options(merge_iterator_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(merge_iterator_modular_test PRIVATE -fsanitize=address,undefined)

add_merge_iterator_modular_test(merge_iterator_modular_test_memcheck)
target_compile_options(merge_iterator_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_scan_modular_test target_name)
    add_executable(${target_name} test/scan_temp/scan_test.cpp)
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/skiplist
    )
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

add_scan_modular_test(scan_modular_test)
target_compile_options(scan_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(scan_modular_test PRIVATE -fsanitize=address,undefined)

add_scan_modular_test(scan_modular_test_memcheck)
target_compile_options(scan_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

add_scan_modular_test(scan_modular_test_tsan)
target_compile_options(scan_modular_test_tsan PRIVATE
    -fsanitize=thread
    -fno-omit-frame-pointer
    -g
    -O1
)
target_link_options(scan_modular_test_tsan PRIVATE -fsanitize=thread)

function(add_block_modular_test target_name)
    add_executable(${target_name} test/block/block_test.cpp)
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endfunction()

add_block_modular_test(block_modular_test)
target_compile_options(block_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(block_modular_test PRIVATE -fsanitize=address,undefined)

add_block_modular_test(block_modular_test_memcheck)
target_compile_options(block_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

function(add_sst_modular_test target_name)
    add_executable(${target_name} test/sst/sst_test.cpp)
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endfunction()

add_sst_modular_test(sst_modular_test)
target_compile_options(sst_modular_test PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
)
target_link_options(sst_modular_test PRIVATE -fsanitize=address,undefined)

add_sst_modular_test(sst_modular_test_memcheck)
target_compile_options(sst_modular_test_memcheck PRIVATE -g -O1 -fno-omit-frame-pointer)

find_program(VALGRIND_EXE NAMES valgrind)

add_custom_target(modular-test
    COMMAND ${CMAKE_COMMAND}
        -DTEST_SANITIZER=$<TARGET_FILE:skiplist_modular_test>
        -DTEST_MEMCHECK=$<TARGET_FILE:skiplist_modular_test_memcheck>
        -DTEST_SANITIZER_2=$<TARGET_FILE:memtable_modular_test>
        -DTEST_MEMCHECK_2=$<TARGET_FILE:memtable_modular_test_memcheck>
        -DTEST_SANITIZER_3=$<TARGET_FILE:lsm_storage_state_modular_test>
        -DTEST_MEMCHECK_3=$<TARGET_FILE:lsm_storage_state_modular_test_memcheck>
        -DTEST_SANITIZER_4=$<TARGET_FILE:lsm_storage_inner_modular_test>
        -DTEST_MEMCHECK_4=$<TARGET_FILE:lsm_storage_inner_modular_test_memcheck>
        -DTEST_SANITIZER_5=$<TARGET_FILE:freeze_modular_test>
        -DTEST_MEMCHECK_5=$<TARGET_FILE:freeze_modular_test_memcheck>
        -DTEST_SANITIZER_6=$<TARGET_FILE:memtable_iterator_modular_test>
        -DTEST_MEMCHECK_6=$<TARGET_FILE:memtable_iterator_modular_test_memcheck>
        -DTEST_SANITIZER_7=$<TARGET_FILE:merge_iterator_modular_test>
        -DTEST_MEMCHECK_7=$<TARGET_FILE:merge_iterator_modular_test_memcheck>
        -DTEST_SANITIZER_8=$<TARGET_FILE:scan_modular_test>
        -DTEST_MEMCHECK_8=$<TARGET_FILE:scan_modular_test_memcheck>
        -DTEST_SANITIZER_9=$<TARGET_FILE:block_modular_test>
        -DTEST_MEMCHECK_9=$<TARGET_FILE:block_modular_test_memcheck>
        -DTEST_SANITIZER_10=$<TARGET_FILE:sst_modular_test>
        -DTEST_MEMCHECK_10=$<TARGET_FILE:sst_modular_test_memcheck>
        -DVALGRIND=${VALGRIND_EXE}
        -P ${CMAKE_SOURCE_DIR}/cmake/modular_test.cmake
    DEPENDS
        skiplist_modular_test
        skiplist_modular_test_memcheck
        memtable_modular_test
        memtable_modular_test_memcheck
        lsm_storage_state_modular_test
        lsm_storage_state_modular_test_memcheck
        lsm_storage_inner_modular_test
        lsm_storage_inner_modular_test_memcheck
        freeze_modular_test
        freeze_modular_test_memcheck
        memtable_iterator_modular_test
        memtable_iterator_modular_test_memcheck
        merge_iterator_modular_test
        merge_iterator_modular_test_memcheck
        scan_modular_test
        scan_modular_test_memcheck
        block_modular_test
        block_modular_test_memcheck
        sst_modular_test
        sst_modular_test_memcheck
    COMMENT "模块测试：功能 + ASan/UBSan + Valgrind Memcheck + 锁"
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
    DEPENDS skiplist_raii_check memtable_raii_check lsm_storage_state_raii_check lsm_storage_inner_raii_check memtable_iterator_raii_check merge_iterator_raii_check scan_raii_check block_raii_check sst_raii_check
    COMMENT "RAII 审查"
    VERBATIM
)
