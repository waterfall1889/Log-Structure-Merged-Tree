cmake_minimum_required(VERSION 3.20)
project(LogStructureMergedTree LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_program(CLANG_FORMAT_EXE NAMES clang-format)

add_custom_target(format-check
    COMMAND ${CMAKE_COMMAND}
        -DCLANG_FORMAT=${CLANG_FORMAT_EXE}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_SOURCE_DIR}/cmake/format_check.cmake
    COMMENT "格式审查"
    VERBATIM
)
