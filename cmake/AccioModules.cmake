# Helpers that define AccioDesk modules, their allowed dependencies and their tests.
#
# Every module is declared with accio_add_module(). The DEPENDS list is the single source of truth
# for what a module may include: tools/check-module-boundaries.cmake reads the table written by
# accio_write_module_table() and fails when a module includes a header of a module it did not declare.

include_guard(GLOBAL)

# Qt components that a module may use. Network is not in the list on purpose: no core module may
# talk to the network (use-cases README, cross-cutting rule 16).
set(ACCIO_ALLOWED_QT_COMPONENTS Core Gui Concurrent Sql)
# UI modules (view models that QML binds to) may also use Qt Qml. Only UI modules and the
# app may depend on a UI module.
set(ACCIO_ALLOWED_QT_COMPONENTS_UI ${ACCIO_ALLOWED_QT_COMPONENTS} Qml)

# All QML modules are written below one folder, so tools (qmllint, qmlls) find them by URI.
set(ACCIO_QML_OUTPUT_DIR "${CMAKE_BINARY_DIR}/qml")

set_property(GLOBAL PROPERTY ACCIO_MODULE_ROWS "")

# accio_set_warnings(<target> [QML_GENERATED])
# Strict warnings for AccioDesk code. Qt headers are system headers and are not affected.
# QML_GENERATED: the target also compiles Qt's generated QML code (qt_add_qml_module); MSVC then
# reports C4702 "unreachable code" inside Qt headers for it (measured with Qt 6.12), so that one
# warning is turned off for such targets.
function(accio_set_warnings target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "QML_GENERATED" "" "")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /external:W0)
        if(arg_QML_GENERATED)
            target_compile_options(${target} PRIVATE /wd4702)
        endif()
        if(ACCIO_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        if(ACCIO_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# accio_add_module(<name> NAMESPACE <ns> [INTERFACE] [UI] [DEPENDS <module>...] [QT <component>...])
#
# Creates the target accio_<name> (alias accio::<name>) from the current folder:
#   include/accio/<ns>/*.h  public headers
#   src/*.cpp, src/*.h      implementation (picked up automatically)
# INTERFACE creates a header-only target (no src/).
# UI marks a module of QML-facing view models: it may use Qt Qml, and non-UI modules may not depend on it.
function(accio_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "INTERFACE;UI" "NAMESPACE" "DEPENDS;QT")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "accio_add_module(${name}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT arg_NAMESPACE)
        message(FATAL_ERROR "accio_add_module(${name}): NAMESPACE is required")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/include/accio/${arg_NAMESPACE}")
        message(FATAL_ERROR "accio_add_module(${name}): missing folder include/accio/${arg_NAMESPACE}")
    endif()

    set(target accio_${name})
    if(arg_INTERFACE)
        add_library(${target} INTERFACE)
        target_include_directories(${target} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_compile_features(${target} INTERFACE cxx_std_20)
        set(visibility INTERFACE)
    else()
        file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
        file(GLOB private_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
        file(GLOB_RECURSE public_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
        if(NOT sources)
            message(FATAL_ERROR "accio_add_module(${name}): no src/*.cpp file (use INTERFACE for header-only modules)")
        endif()
        add_library(${target} STATIC ${sources} ${private_headers} ${public_headers})
        target_include_directories(${target}
            PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
            PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_features(${target} PUBLIC cxx_std_20)
        accio_set_warnings(${target})
        set(visibility PUBLIC)
    endif()
    add_library(accio::${name} ALIAS ${target})

    foreach(dep IN LISTS arg_DEPENDS)
        if(NOT TARGET accio_${dep})
            message(FATAL_ERROR "accio_add_module(${name}): dependency '${dep}' is unknown or declared later. Declare modules in dependency order in the root CMakeLists.txt.")
        endif()
        get_target_property(dep_is_ui accio_${dep} ACCIO_UI_MODULE)
        if(dep_is_ui AND NOT arg_UI)
            message(FATAL_ERROR "accio_add_module(${name}): '${dep}' is a UI module; only UI modules and the app may depend on it")
        endif()
        target_link_libraries(${target} ${visibility} accio_${dep})
    endforeach()

    if(arg_UI)
        set(allowed_qt ${ACCIO_ALLOWED_QT_COMPONENTS_UI})
    else()
        set(allowed_qt ${ACCIO_ALLOWED_QT_COMPONENTS})
    endif()
    set_target_properties(${target} PROPERTIES ACCIO_UI_MODULE "${arg_UI}")
    if(arg_UI)
        # Qt's generated QML type registration includes each header by its bare file name.
        target_include_directories(${target} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include/accio/${arg_NAMESPACE}")
    endif()
    foreach(component IN LISTS arg_QT)
        if(NOT component IN_LIST allowed_qt)
            message(FATAL_ERROR "accio_add_module(${name}): Qt component '${component}' is not allowed in this module (allowed: ${allowed_qt})")
        endif()
        target_link_libraries(${target} ${visibility} Qt6::${component})
    endforeach()

    string(JOIN "," dep_list ${arg_DEPENDS})
    set_property(GLOBAL APPEND PROPERTY ACCIO_MODULE_ROWS
        "${name}|${arg_NAMESPACE}|${CMAKE_CURRENT_SOURCE_DIR}|${dep_list}")
endfunction()

# accio_write_module_table(<file>)
# Writes one line per module: name|namespace|folder|dep1,dep2
function(accio_write_module_table file)
    get_property(rows GLOBAL PROPERTY ACCIO_MODULE_ROWS)
    string(JOIN "\n" content ${rows})
    file(WRITE "${file}" "${content}\n")
endfunction()

# accio_set_test_environment(<test>...)
# Lets a test find the Qt DLLs and run without a screen, from any shell or IDE.
function(accio_set_test_environment)
    set(qt_bin "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}")
    set(env "PATH=path_list_prepend:${qt_bin};QT_QPA_PLATFORM=set:offscreen;QT_QUICK_BACKEND=set:software")
    if(WIN32)
        # The off-screen platform ships no fonts; use the Windows fonts so text is laid out for real.
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" fonts_dir)
        list(APPEND env "QT_QPA_FONTDIR=set:${fonts_dir}")
    endif()
    set_tests_properties(${ARGN} PROPERTIES ENVIRONMENT_MODIFICATION "${env}")
endfunction()

# accio_add_module_tests(<folder> LIBS <target>...)
# Every tests/<folder>/tst_*.cpp becomes one executable and one CTest test with the same name.
# Test helpers in tests/support are on the include path.
function(accio_add_module_tests folder)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LIBS")
    file(GLOB test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${folder}/tst_*.cpp")
    foreach(source IN LISTS test_sources)
        get_filename_component(test_name "${source}" NAME_WE)
        qt_add_executable(${test_name} "${source}")
        target_link_libraries(${test_name} PRIVATE ${arg_LIBS} Qt6::Test)
        target_include_directories(${test_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
        accio_set_warnings(${test_name})
        # TAP output: Qt 6.12's default plain-text logger prints nothing when its output is a pipe
        # (measured 2026-11-12), so ctest would show no failure details. Run the .exe directly for text.
        add_test(NAME ${test_name} COMMAND ${test_name} -o -,tap)
        accio_set_test_environment(${test_name})
    endforeach()
endfunction()
