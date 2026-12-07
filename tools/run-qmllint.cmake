# Runs qmllint on all QML modules and fails if it prints any warning or error (qmllint itself exits 0 on
# warnings). Usage: cmake -DBUILD_DIR=<build dir> -P tools/run-qmllint.cmake
cmake_minimum_required(VERSION 3.25)
execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target all_qmllint
    OUTPUT_VARIABLE out ERROR_VARIABLE out RESULT_VARIABLE result)
string(REGEX MATCHALL "Warning: [^\n]*" warnings "${out}")
list(LENGTH warnings count)
if(NOT result EQUAL 0 OR count GREATER 0)
    message("${out}")
    message(FATAL_ERROR "qmllint: ${count} warning(s), exit code ${result}")
endif()
message(STATUS "qmllint: no warnings")
