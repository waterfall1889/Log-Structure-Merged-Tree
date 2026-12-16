if(NOT CLANG_TIDY)
    message(FATAL_ERROR "未找到 clang-tidy。安装：sudo apt install clang-tidy")
endif()

if(NOT SOURCE_DIR OR NOT BINARY_DIR)
    message(FATAL_ERROR "SOURCE_DIR 或 BINARY_DIR 未设置")
endif()

set(TIDY_FILES
    ${SOURCE_DIR}/test/memtable/day1_memtable_raii_check.cpp
    ${SOURCE_DIR}/test/merge_iterator/day2_merge_iterator_raii_check.cpp
    ${SOURCE_DIR}/test/block/day3_block_raii_check.cpp
    ${SOURCE_DIR}/test/sst/day4_sst_raii_check.cpp
    ${SOURCE_DIR}/test/block_cache/block_cache_raii_check.cpp
    ${SOURCE_DIR}/test/read_path/day5_read_path_raii_check.cpp
    ${SOURCE_DIR}/test/write_path/day6_write_path_raii_check.cpp
    ${SOURCE_DIR}/test/bloom/day7_bloom_raii_check.cpp
)
set(TIDY_FAILED FALSE)
if(NOT TIDY_FILES)
    message(FATAL_ERROR "没有 RAII 审查文件")
endif()
foreach(TIDY_FILE ${TIDY_FILES})
    execute_process(
        COMMAND ${CLANG_TIDY} -p ${BINARY_DIR} ${TIDY_FILE}
        RESULT_VARIABLE TIDY_RESULT
    )
    if(NOT TIDY_RESULT EQUAL 0)
        message(STATUS "RAII 审查未通过: ${TIDY_FILE}")
        set(TIDY_FAILED TRUE)
    endif()
endforeach()

if(TIDY_FAILED)
    message(FATAL_ERROR "RAII 审查未通过")
endif()
