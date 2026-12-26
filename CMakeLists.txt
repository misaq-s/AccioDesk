cmake_minimum_required(VERSION 3.25)

# MSVC: embed debug info in the object files (/Z7 instead of /Zi). No mspdbsrv.exe is needed, so
# Debug builds (including CMake's TryCompile inside project()) work inside sandboxed agents.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")

project(AccioDesk
    VERSION 0.2.0
    DESCRIPTION "Lightweight offline file manager with a by-type library"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(ACCIO_WARNINGS_AS_ERRORS "Treat compiler warnings in AccioDesk code as errors" ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Sql Qml Quick QuickControls2 Test LinguistTools)
qt_standard_project_setup(REQUIRES 6.8 I18N_TRANSLATED_LANGUAGES fa)

if(MSVC)
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus /Zc:preprocessor)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

include(cmake/AccioModules.cmake)

enable_testing()

# Modules. Order matters: a module can only depend on modules declared before it.
add_subdirectory(modules/core-api)
add_subdirectory(modules/core-text)
add_subdirectory(modules/scope)
add_subdirectory(modules/core-locale)
add_subdirectory(modules/core-classify)
add_subdirectory(modules/core-index)
add_subdirectory(modules/scan-win)
add_subdirectory(modules/watch-win)
add_subdirectory(modules/platform-win)
add_subdirectory(modules/thumbs)
add_subdirectory(modules/cleaner)
add_subdirectory(modules/ui-models)

add_subdirectory(app)
add_subdirectory(tests)

# Module boundary check (runs as a normal test).
accio_write_module_table("${CMAKE_BINARY_DIR}/accio-modules.txt")
add_test(NAME module_boundaries
    COMMAND "${CMAKE_COMMAND}"
        "-DMODULE_TABLE=${CMAKE_BINARY_DIR}/accio-modules.txt"
        -P "${CMAKE_SOURCE_DIR}/tools/check-module-boundaries.cmake")
