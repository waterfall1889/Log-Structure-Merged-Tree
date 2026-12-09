if(NOT CLANG_TIDY)
    message(FATAL_ERROR "未找到 clang-tidy。安装：sudo apt install clang-tidy")
endif()

if(NOT SOURCE_DIR OR NOT BINARY_DIR)
    message(FATAL_ERROR "SOURCE_DIR 或 BINARY_DIR 未设置")
endif()

set(TIDY_FAILED FALSE)
foreach(TIDY_FILE
        ${SOURCE_DIR}/test/memTable/RAII_Check/skiplist_raii_check.cpp
        ${SOURCE_DIR}/test/memTable/RAII_Check/memtable_raii_check.cpp
        ${SOURCE_DIR}/test/memTable/RAII_Check/lsm_storage_state_raii_check.cpp
        ${SOURCE_DIR}/test/memTable/RAII_Check/lsm_storage_inner_raii_check.cpp
        ${SOURCE_DIR}/test/memTableIterator/memtable_iterator_raii_check.cpp
        ${SOURCE_DIR}/test/mergeIterator/merge_iterator_raii_check.cpp
        ${SOURCE_DIR}/test/scan_temp/scan_raii_check.cpp
        ${SOURCE_DIR}/test/block/block_raii_check.cpp
        ${SOURCE_DIR}/test/sst/sst_raii_check.cpp)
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
