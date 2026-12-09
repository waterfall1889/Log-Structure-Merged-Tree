if(NOT CLANG_FORMAT)
    message(FATAL_ERROR "未找到 clang-format。安装：sudo apt install clang-format")
endif()

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR 未设置")
endif()

set(FORMAT_FILES
    ${SOURCE_DIR}/src/skiplist/skiplist.h
    ${SOURCE_DIR}/src/skiplist/skiplist.cpp
    ${SOURCE_DIR}/src/memTable/memTable.h
    ${SOURCE_DIR}/src/memTable/memTable.cpp
    ${SOURCE_DIR}/src/memTable/memTableIterator.h
    ${SOURCE_DIR}/src/mergeIterator/mergeIterator.h
    ${SOURCE_DIR}/src/mergeIterator/mergeIterator.cpp
    ${SOURCE_DIR}/src/lsmIterator/lsmIterator.h
    ${SOURCE_DIR}/src/lsmIterator/lsmIterator.cpp
    ${SOURCE_DIR}/src/block/block.h
    ${SOURCE_DIR}/src/block/block.cpp
    ${SOURCE_DIR}/src/block/blockBuilder.h
    ${SOURCE_DIR}/src/block/blockBuilder.cpp
    ${SOURCE_DIR}/src/block/blockIterator.h
    ${SOURCE_DIR}/src/block/blockIterator.cpp
    ${SOURCE_DIR}/src/sst/sst.h
    ${SOURCE_DIR}/src/sst/sst.cpp
    ${SOURCE_DIR}/src/sst/sstBuilder.h
    ${SOURCE_DIR}/src/sst/sstBuilder.cpp
    ${SOURCE_DIR}/src/sst/sstIterator.h
    ${SOURCE_DIR}/src/sst/sstIterator.cpp
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageState.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageInner.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageInner.cpp
    ${SOURCE_DIR}/test/memTable/RAII_Check/skiplist_raii_check.cpp
    ${SOURCE_DIR}/test/memTable/RAII_Check/memtable_raii_check.cpp
    ${SOURCE_DIR}/test/memTable/RAII_Check/lsm_storage_state_raii_check.cpp
    ${SOURCE_DIR}/test/memTable/RAII_Check/lsm_storage_inner_raii_check.cpp
    ${SOURCE_DIR}/test/memTable/Modular_Test/skiplist_test.cpp
    ${SOURCE_DIR}/test/memTable/Modular_Test/memtable_test.cpp
    ${SOURCE_DIR}/test/memTable/Modular_Test/lsm_storage_state_test.cpp
    ${SOURCE_DIR}/test/memTable/Modular_Test/lsm_storage_inner_test.cpp
    ${SOURCE_DIR}/test/freeze/freeze_test.cpp
    ${SOURCE_DIR}/test/memTableIterator/memtable_iterator_test.cpp
    ${SOURCE_DIR}/test/memTableIterator/memtable_iterator_raii_check.cpp
    ${SOURCE_DIR}/test/mergeIterator/merge_iterator_test.cpp
    ${SOURCE_DIR}/test/mergeIterator/merge_iterator_raii_check.cpp
    ${SOURCE_DIR}/test/scan_temp/scan_test.cpp
    ${SOURCE_DIR}/test/scan_temp/scan_raii_check.cpp
    ${SOURCE_DIR}/test/block/block_test.cpp
    ${SOURCE_DIR}/test/block/block_raii_check.cpp
    ${SOURCE_DIR}/test/sst/sst_test.cpp
    ${SOURCE_DIR}/test/sst/sst_raii_check.cpp
)

execute_process(
    COMMAND ${CLANG_FORMAT} --dry-run --Werror ${FORMAT_FILES}
    RESULT_VARIABLE FORMAT_RESULT
)

if(NOT FORMAT_RESULT EQUAL 0)
    message(FATAL_ERROR "格式审查未通过")
endif()
