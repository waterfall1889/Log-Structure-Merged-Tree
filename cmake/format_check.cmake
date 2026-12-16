if(NOT CLANG_FORMAT)
    message(FATAL_ERROR "未找到 clang-format。安装：sudo apt install clang-format")
endif()

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR 未设置")
endif()

set(FORMAT_FILES
    ${SOURCE_DIR}/src/common/bytes.h
    ${SOURCE_DIR}/src/common/bound.h
    ${SOURCE_DIR}/src/skiplist/skiplist.h
    ${SOURCE_DIR}/src/skiplist/skiplist.cpp
    ${SOURCE_DIR}/src/memTable/memTable.h
    ${SOURCE_DIR}/src/memTable/memTable.cpp
    ${SOURCE_DIR}/src/memTable/memTableIterator.h
    ${SOURCE_DIR}/src/memTable/memTableIterator.cpp
    ${SOURCE_DIR}/src/iterators/mergeIterator.h
    ${SOURCE_DIR}/src/iterators/twoMergeIterator.h
    ${SOURCE_DIR}/src/iterators/fusedIterator.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageOptions.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageState.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageState.cpp
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageInner.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmStorageInner.cpp
    ${SOURCE_DIR}/src/lsmStorageEngine/miniLsm.h
    ${SOURCE_DIR}/src/lsmStorageEngine/miniLsm.cpp
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmIterator.h
    ${SOURCE_DIR}/src/lsmStorageEngine/lsmIterator.cpp
    ${SOURCE_DIR}/src/block/block.h
    ${SOURCE_DIR}/src/block/block.cpp
    ${SOURCE_DIR}/src/block/blockBuilder.h
    ${SOURCE_DIR}/src/block/blockBuilder.cpp
    ${SOURCE_DIR}/src/block/blockIterator.h
    ${SOURCE_DIR}/src/block/blockIterator.cpp
    ${SOURCE_DIR}/src/sst/blockCache.h
    ${SOURCE_DIR}/src/sst/blockCache.cpp
    ${SOURCE_DIR}/src/sst/bloom.h
    ${SOURCE_DIR}/src/sst/bloom.cpp
    ${SOURCE_DIR}/src/sst/sst.h
    ${SOURCE_DIR}/src/sst/sst.cpp
    ${SOURCE_DIR}/src/sst/sstBuilder.h
    ${SOURCE_DIR}/src/sst/sstBuilder.cpp
    ${SOURCE_DIR}/src/sst/sstIterator.h
    ${SOURCE_DIR}/src/sst/sstIterator.cpp
    ${SOURCE_DIR}/test/memtable/day1_memtable_test.cpp
    ${SOURCE_DIR}/test/memtable/day1_memtable_raii_check.cpp
    ${SOURCE_DIR}/test/merge_iterator/day2_merge_iterator_test.cpp
    ${SOURCE_DIR}/test/merge_iterator/day2_merge_iterator_raii_check.cpp
    ${SOURCE_DIR}/test/block/day3_block_test.cpp
    ${SOURCE_DIR}/test/block/day3_block_raii_check.cpp
    ${SOURCE_DIR}/test/sst/day4_sst_test.cpp
    ${SOURCE_DIR}/test/sst/day4_sst_raii_check.cpp
    ${SOURCE_DIR}/test/block_cache/block_cache_test.cpp
    ${SOURCE_DIR}/test/block_cache/block_cache_raii_check.cpp
    ${SOURCE_DIR}/test/read_path/day5_read_path_test.cpp
    ${SOURCE_DIR}/test/read_path/day5_read_path_raii_check.cpp
    ${SOURCE_DIR}/test/write_path/day6_write_path_test.cpp
    ${SOURCE_DIR}/test/write_path/day6_write_path_raii_check.cpp
    ${SOURCE_DIR}/test/bloom/day7_bloom_test.cpp
    ${SOURCE_DIR}/test/bloom/day7_bloom_raii_check.cpp
)

execute_process(
    COMMAND ${CLANG_FORMAT} --dry-run --Werror ${FORMAT_FILES}
    RESULT_VARIABLE FORMAT_RESULT
)

if(NOT FORMAT_RESULT EQUAL 0)
    message(FATAL_ERROR "格式审查未通过")
endif()
