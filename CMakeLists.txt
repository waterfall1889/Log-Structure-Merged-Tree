cmake_minimum_required(VERSION 3.20)
project(LogStructureMergedTree LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Threads REQUIRED)
find_program(CLANG_FORMAT_EXE NAMES clang-format)
find_program(CLANG_TIDY_EXE NAMES clang-tidy)
find_program(VALGRIND_EXE NAMES valgrind)

set(LSM_ENGINE_SOURCES
    src/skiplist/skiplist.cpp
    src/memTable/memTable.cpp
    src/memTable/memTableIterator.cpp
    src/lsmStorageEngine/lsmStorageState.cpp
    src/lsmStorageEngine/lsmStorageInner.cpp
    src/lsmStorageEngine/miniLsm.cpp
    src/lsmStorageEngine/lsmIterator.cpp
    src/block/block.cpp
    src/block/blockBuilder.cpp
    src/block/blockIterator.cpp
    src/sst/blockCache.cpp
    src/sst/bloom.cpp
    src/sst/sst.cpp
    src/sst/sstBuilder.cpp
    src/sst/sstIterator.cpp
)

add_library(lsm_engine STATIC ${LSM_ENGINE_SOURCES})
target_include_directories(lsm_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lsm_engine PUBLIC Threads::Threads)

function(add_module_test target_name source)
    add_executable(${target_name} ${source} ${LSM_ENGINE_SOURCES})
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(${target_name} PRIVATE Threads::Threads)
endfunction()

function(add_asan target_name)
    target_compile_options(${target_name} PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
        -g
    )
    target_link_options(${target_name} PRIVATE -fsanitize=address,undefined)
endfunction()

function(add_memcheck target_name)
    target_compile_options(${target_name} PRIVATE -g -O1 -fno-omit-frame-pointer)
endfunction()

function(add_tsan target_name)
    target_compile_options(${target_name} PRIVATE
        -fsanitize=thread
        -fno-omit-frame-pointer
        -g
        -O1
    )
    target_link_options(${target_name} PRIVATE -fsanitize=thread)
endfunction()

add_module_test(day1_memtable_test test/memtable/day1_memtable_test.cpp)
add_asan(day1_memtable_test)
add_module_test(day1_memtable_test_memcheck test/memtable/day1_memtable_test.cpp)
add_memcheck(day1_memtable_test_memcheck)
add_module_test(day1_memtable_test_tsan test/memtable/day1_memtable_test.cpp)
add_tsan(day1_memtable_test_tsan)

add_module_test(day2_merge_iterator_test test/merge_iterator/day2_merge_iterator_test.cpp)
add_asan(day2_merge_iterator_test)
add_module_test(day2_merge_iterator_test_memcheck test/merge_iterator/day2_merge_iterator_test.cpp)
add_memcheck(day2_merge_iterator_test_memcheck)
add_module_test(day2_merge_iterator_test_tsan test/merge_iterator/day2_merge_iterator_test.cpp)
add_tsan(day2_merge_iterator_test_tsan)

add_module_test(day3_block_test test/block/day3_block_test.cpp)
add_asan(day3_block_test)
add_module_test(day3_block_test_memcheck test/block/day3_block_test.cpp)
add_memcheck(day3_block_test_memcheck)
add_module_test(day3_block_test_tsan test/block/day3_block_test.cpp)
add_tsan(day3_block_test_tsan)

add_module_test(day4_sst_test test/sst/day4_sst_test.cpp)
add_asan(day4_sst_test)
add_module_test(day4_sst_test_memcheck test/sst/day4_sst_test.cpp)
add_memcheck(day4_sst_test_memcheck)
add_module_test(day4_sst_test_tsan test/sst/day4_sst_test.cpp)
add_tsan(day4_sst_test_tsan)

add_module_test(block_cache_test test/block_cache/block_cache_test.cpp)
add_asan(block_cache_test)
add_module_test(block_cache_test_memcheck test/block_cache/block_cache_test.cpp)
add_memcheck(block_cache_test_memcheck)
add_module_test(block_cache_test_tsan test/block_cache/block_cache_test.cpp)
add_tsan(block_cache_test_tsan)

add_module_test(day5_read_path_test test/read_path/day5_read_path_test.cpp)
add_asan(day5_read_path_test)
add_module_test(day5_read_path_test_memcheck test/read_path/day5_read_path_test.cpp)
add_memcheck(day5_read_path_test_memcheck)
add_module_test(day5_read_path_test_tsan test/read_path/day5_read_path_test.cpp)
add_tsan(day5_read_path_test_tsan)

add_module_test(day6_write_path_test test/write_path/day6_write_path_test.cpp)
add_asan(day6_write_path_test)
add_module_test(day6_write_path_test_memcheck test/write_path/day6_write_path_test.cpp)
add_memcheck(day6_write_path_test_memcheck)
add_module_test(day6_write_path_test_tsan test/write_path/day6_write_path_test.cpp)
add_tsan(day6_write_path_test_tsan)

add_module_test(day7_bloom_test test/bloom/day7_bloom_test.cpp)
add_asan(day7_bloom_test)
add_module_test(day7_bloom_test_memcheck test/bloom/day7_bloom_test.cpp)
add_memcheck(day7_bloom_test_memcheck)
add_module_test(day7_bloom_test_tsan test/bloom/day7_bloom_test.cpp)
add_tsan(day7_bloom_test_tsan)

add_library(day1_memtable_raii_check OBJECT test/memtable/day1_memtable_raii_check.cpp)
target_include_directories(day1_memtable_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day1_memtable_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day2_merge_iterator_raii_check OBJECT
    test/merge_iterator/day2_merge_iterator_raii_check.cpp)
target_include_directories(day2_merge_iterator_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day2_merge_iterator_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day3_block_raii_check OBJECT test/block/day3_block_raii_check.cpp)
target_include_directories(day3_block_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day3_block_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day4_sst_raii_check OBJECT test/sst/day4_sst_raii_check.cpp)
target_include_directories(day4_sst_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day4_sst_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(block_cache_raii_check OBJECT test/block_cache/block_cache_raii_check.cpp)
target_include_directories(block_cache_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(block_cache_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day5_read_path_raii_check OBJECT test/read_path/day5_read_path_raii_check.cpp)
target_include_directories(day5_read_path_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day5_read_path_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day6_write_path_raii_check OBJECT test/write_path/day6_write_path_raii_check.cpp)
target_include_directories(day6_write_path_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day6_write_path_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_library(day7_bloom_raii_check OBJECT test/bloom/day7_bloom_raii_check.cpp)
target_include_directories(day7_bloom_raii_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(day7_bloom_raii_check PROPERTIES EXCLUDE_FROM_ALL TRUE)

add_custom_target(modular-test
    COMMAND ${CMAKE_COMMAND}
        -DTEST_SANITIZER=$<TARGET_FILE:day1_memtable_test>
        -DTEST_MEMCHECK=$<TARGET_FILE:day1_memtable_test_memcheck>
        -DTEST_SANITIZER_2=$<TARGET_FILE:day2_merge_iterator_test>
        -DTEST_MEMCHECK_2=$<TARGET_FILE:day2_merge_iterator_test_memcheck>
        -DTEST_SANITIZER_3=$<TARGET_FILE:block_cache_test>
        -DTEST_MEMCHECK_3=$<TARGET_FILE:block_cache_test_memcheck>
        -DTEST_SANITIZER_4=$<TARGET_FILE:day3_block_test>
        -DTEST_MEMCHECK_4=$<TARGET_FILE:day3_block_test_memcheck>
        -DTEST_SANITIZER_5=$<TARGET_FILE:day4_sst_test>
        -DTEST_MEMCHECK_5=$<TARGET_FILE:day4_sst_test_memcheck>
        -DTEST_SANITIZER_6=$<TARGET_FILE:day5_read_path_test>
        -DTEST_MEMCHECK_6=$<TARGET_FILE:day5_read_path_test_memcheck>
        -DTEST_SANITIZER_7=$<TARGET_FILE:day6_write_path_test>
        -DTEST_MEMCHECK_7=$<TARGET_FILE:day6_write_path_test_memcheck>
        -DTEST_SANITIZER_8=$<TARGET_FILE:day7_bloom_test>
        -DTEST_MEMCHECK_8=$<TARGET_FILE:day7_bloom_test_memcheck>
        -DVALGRIND=${VALGRIND_EXE}
        -P ${CMAKE_SOURCE_DIR}/cmake/modular_test.cmake
    DEPENDS
        day1_memtable_test
        day1_memtable_test_memcheck
        day2_merge_iterator_test
        day2_merge_iterator_test_memcheck
        block_cache_test
        block_cache_test_memcheck
        day3_block_test
        day3_block_test_memcheck
        day4_sst_test
        day4_sst_test_memcheck
        day5_read_path_test
        day5_read_path_test_memcheck
        day6_write_path_test
        day6_write_path_test_memcheck
        day7_bloom_test
        day7_bloom_test_memcheck
    COMMENT "模块测试：功能 + ASan/UBSan + Valgrind Memcheck"
    VERBATIM
)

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
    DEPENDS day1_memtable_raii_check day2_merge_iterator_raii_check day3_block_raii_check
            day4_sst_raii_check block_cache_raii_check day5_read_path_raii_check
            day6_write_path_raii_check day7_bloom_raii_check
    COMMENT "RAII 审查"
    VERBATIM
)
