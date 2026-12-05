if(NOT CLANG_TIDY)
    message(FATAL_ERROR "未找到 clang-tidy。安装：sudo apt install clang-tidy")
endif()

if(NOT SOURCE_DIR OR NOT BINARY_DIR)
    message(FATAL_ERROR "SOURCE_DIR 或 BINARY_DIR 未设置")
endif()

execute_process(
    COMMAND ${CLANG_TIDY} -p ${BINARY_DIR}
            ${SOURCE_DIR}/test/RAII_Check/skiplist_raii_check.cpp
    RESULT_VARIABLE TIDY_RESULT
)

if(NOT TIDY_RESULT EQUAL 0)
    message(FATAL_ERROR "RAII 审查未通过")
endif()
