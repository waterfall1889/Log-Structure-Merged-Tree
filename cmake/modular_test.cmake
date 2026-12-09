if(NOT VALGRIND)
    message(FATAL_ERROR "未找到 valgrind。安装：sudo apt install valgrind")
endif()

set(SANITIZER_BINARIES "")
set(MEMCHECK_BINARIES "")
if(TEST_SANITIZER AND TEST_MEMCHECK)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK}")
endif()
if(TEST_SANITIZER_2 AND TEST_MEMCHECK_2)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_2}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_2}")
endif()
if(TEST_SANITIZER_3 AND TEST_MEMCHECK_3)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_3}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_3}")
endif()
if(TEST_SANITIZER_4 AND TEST_MEMCHECK_4)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_4}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_4}")
endif()
if(TEST_SANITIZER_5 AND TEST_MEMCHECK_5)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_5}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_5}")
endif()
if(TEST_SANITIZER_6 AND TEST_MEMCHECK_6)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_6}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_6}")
endif()
if(TEST_SANITIZER_7 AND TEST_MEMCHECK_7)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_7}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_7}")
endif()
if(TEST_SANITIZER_8 AND TEST_MEMCHECK_8)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_8}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_8}")
endif()
if(TEST_SANITIZER_9 AND TEST_MEMCHECK_9)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_9}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_9}")
endif()
if(TEST_SANITIZER_10 AND TEST_MEMCHECK_10)
    list(APPEND SANITIZER_BINARIES "${TEST_SANITIZER_10}")
    list(APPEND MEMCHECK_BINARIES "${TEST_MEMCHECK_10}")
endif()
if(SANITIZER_BINARIES STREQUAL "")
    message(FATAL_ERROR "测试程序路径未设置")
endif()

set(MODULE_FAILED FALSE)
foreach(BIN ${SANITIZER_BINARIES})
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env
                ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:halt_on_error=1
                UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
                ${BIN}
        RESULT_VARIABLE SANITIZER_RESULT
    )
    if(NOT SANITIZER_RESULT EQUAL 0)
        message(STATUS "ASan/UBSan 模块测试未通过: ${BIN}")
        set(MODULE_FAILED TRUE)
    endif()
endforeach()

foreach(BIN ${MEMCHECK_BINARIES})
    execute_process(
        COMMAND ${VALGRIND}
                --tool=memcheck
                --leak-check=full
                --show-leak-kinds=all
                --errors-for-leak-kinds=definite,indirect,possible
                --error-exitcode=1
                --track-origins=yes
                ${BIN}
        RESULT_VARIABLE VALGRIND_RESULT
    )
    if(NOT VALGRIND_RESULT EQUAL 0)
        message(STATUS "Valgrind Memcheck 未通过: ${BIN}")
        set(MODULE_FAILED TRUE)
    endif()
endforeach()

if(MODULE_FAILED)
    message(FATAL_ERROR "模块测试未通过")
endif()
