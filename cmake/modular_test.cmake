if(NOT TEST_SANITIZER OR NOT TEST_MEMCHECK)
    message(FATAL_ERROR "测试程序路径未设置")
endif()

if(NOT VALGRIND)
    message(FATAL_ERROR "未找到 valgrind。安装：sudo apt install valgrind")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} -E env
            ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:halt_on_error=1
            UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
            ${TEST_SANITIZER}
    RESULT_VARIABLE SANITIZER_RESULT
)
if(NOT SANITIZER_RESULT EQUAL 0)
    message(FATAL_ERROR "ASan/UBSan 模块测试未通过")
endif()

execute_process(
    COMMAND ${VALGRIND}
            --tool=memcheck
            --leak-check=full
            --show-leak-kinds=all
            --errors-for-leak-kinds=definite,indirect,possible
            --error-exitcode=1
            --track-origins=yes
            ${TEST_MEMCHECK}
    RESULT_VARIABLE VALGRIND_RESULT
)
if(NOT VALGRIND_RESULT EQUAL 0)
    message(FATAL_ERROR "Valgrind Memcheck 未通过")
endif()
