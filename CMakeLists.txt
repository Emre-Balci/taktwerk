cmake_minimum_required(VERSION 3.21)

project(takt
    VERSION 0.1.0
    DESCRIPTION "Real-time C++17 foundation library and application patterns"
    LANGUAGES CXX)

if(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "Windows" OR
        CMAKE_SYSTEM_NAME STREQUAL "Android" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR
        CMAKE_SYSTEM_NAME STREQUAL "iOS"))
    message(FATAL_ERROR "takt targets Linux, Windows, Android, macOS and iOS only")
endif()
# On Android, a 64-bit ABI (arm64-v8a, x86_64): the 32-bit ones have a 32-bit time_t and off_t.
# core/config.hpp checks the API level.
if(ANDROID AND NOT (CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "takt needs a 64-bit Android ABI (arm64-v8a or x86_64), not ${CMAKE_ANDROID_ARCH_ABI}")
endif()

set(TAKT_IS_TOP_LEVEL ${PROJECT_IS_TOP_LEVEL})
# An iOS app is a bundle: the test and example programs are for the other systems.
if(IOS)
    set(TAKT_PROGRAMS_DEFAULT OFF)
else()
    set(TAKT_PROGRAMS_DEFAULT ${TAKT_IS_TOP_LEVEL})
endif()

option(TAKT_BUILD_TESTS "Build unit tests" ${TAKT_PROGRAMS_DEFAULT})
# The HTTPS client (takt-net) needs libcurl (Linux, macOS) or WinHTTP (Windows): AUTO builds it where the system
# has them, ON insists (an error without libcurl), OFF leaves it out. Android and iOS have no such library: AUTO is OFF.
set(TAKT_BUILD_NET AUTO CACHE STRING "Build takt-net, the HTTPS client: AUTO, ON or OFF")
set_property(CACHE TAKT_BUILD_NET PROPERTY STRINGS AUTO ON OFF)
option(TAKT_BUILD_EXAMPLES "Build examples" ${TAKT_PROGRAMS_DEFAULT})
option(TAKT_BUILD_FUZZERS "Build the libFuzzer targets (Clang only)" OFF)
option(TAKT_INSTALL "Install the libraries, headers and CMake package files" ${TAKT_IS_TOP_LEVEL})
option(TAKT_WARNINGS_AS_ERRORS "Treat warnings as errors" ${TAKT_IS_TOP_LEVEL})
option(TAKT_ENABLE_EXCEPTIONS "Compile with exceptions and RTTI" OFF)
option(TAKT_ENABLE_CLANG_TIDY "Run clang-tidy during the build" OFF)
set(TAKT_SANITIZER "" CACHE STRING "Sanitizers to enable, e.g. address,undefined or thread")
# macOS and iOS lack calls of Linux beyond POSIX and use portable POSIX code in their place. This
# option uses that code on Linux too, so that the tests cover it where they run (see config.hpp).
option(TAKT_PORTABLE_POSIX "Use the portable POSIX code of macOS and iOS on Linux too" OFF)

if(TAKT_BUILD_FUZZERS AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "TAKT_BUILD_FUZZERS needs Clang (libFuzzer), not ${CMAKE_CXX_COMPILER_ID}")
endif()

# The merge gate in the submodule hemmwerk builds everything with its own frozen flags. Its presets (gate-takt-*) turn
# this on; no other build needs the submodule.
option(TAKT_HEMMWERK "Build with the frozen flags of the merge gate, for its checks" OFF)

if(NOT TAKT_HEMMWERK)  # the frozen flags contain -std=c++17
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT TAKT_HEMMWERK AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(MSVC AND (NOT TAKT_ENABLE_EXCEPTIONS))
    # CMake's default flags turn on exceptions and RTTI (/EHsc /GR). takt::options turns both off;
    # removing the defaults here, for this project's own targets, spares cl's warning D9025 about
    # overriding them.
    string(REGEX REPLACE "(^| )/(EHsc|GR)( |$)" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

include(GNUInstallDirs)
if(TAKT_HEMMWERK)
    include(hemmwerk/cmake/FrozenBuild.cmake)
    add_library(takt_options INTERFACE)
    add_library(takt::options ALIAS takt_options)
    target_link_libraries(takt_options INTERFACE product_flags)
    set(TAKT_TEST_OPTIONS test_flags)
    set(TAKT_INSTALL OFF)
    set(TAKT_BUILD_FUZZERS ${RT_BUILD_FUZZERS})
else()
    include(cmake/TaktOptions.cmake)
    set(TAKT_TEST_OPTIONS takt::options)
endif()

find_package(Threads REQUIRED)

# The version header is generated from the project() version into the build tree, next to the
# installed copy of the other headers.
configure_file(cmake/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/include/takt/core/version.hpp @ONLY)

# The project builds three libraries, whose headers share the include root include/takt/:
# - takt-base (takt::base): the real-time foundation, groups core, numeric, containers,
#   concurrency, time, system, diagnostics, control, protocol, json and file;
# - takt (takt::takt): patterns for building larger applications on top of it, groups
#   functional, object, event, state, task, app and cli. It links takt-base, so takt::takt gives
#   both;
# - takt-net (takt::net): the HTTPS client, group net. It links takt-base, and the system's HTTPS
#   library (libcurl or WinHTTP); optional (TAKT_BUILD_NET).
# takt-base builds on its own: none of its files includes a header of a group of takt or of takt-net
# (tests/check_layering.cmake checks this).
set(TAKT_GROUPS functional object event state task app cli)
set(TAKT_NET_GROUPS net)

# Sources mirror the header groups in include/takt/<group>/. A component whose implementation is
# mostly platform-specific has a <name>_posix.cpp and a <name>_win32.cpp next to its <name>.cpp.
add_library(takt-base
    src/core/assert.cpp
    src/diagnostics/logger.cpp
    src/file/file.cpp
    src/file/mapped_file.cpp
    src/file/serial_port.cpp
    src/file/whole_file.cpp
    src/json/json_reader.cpp
    src/json/json_writer.cpp
    src/numeric/float.cpp
    src/numeric/number_text.cpp
    src/protocol/rate_limiter.cpp
    src/system/memory.cpp
    src/system/thread.cpp
    src/time/clock.cpp)
if(WIN32)
    target_sources(takt-base PRIVATE
        src/detail/overlapped_io.cpp
        src/file/serial_port_win32.cpp
        src/system/thread_win32.cpp)
else()
    target_sources(takt-base PRIVATE
        src/file/serial_port_posix.cpp
        src/system/thread_posix.cpp)
endif()
add_library(takt::base ALIAS takt-base)
# A shared build (BUILD_SHARED_LIBS) exports every function on Windows too, as on Linux.
set_target_properties(takt-base PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

target_include_directories(takt-base
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
           $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(takt-base PUBLIC cxx_std_17)
if(TAKT_PORTABLE_POSIX)
    target_compile_definitions(takt-base PUBLIC TAKT_PORTABLE_POSIX)
endif()
target_link_libraries(takt-base
    PUBLIC Threads::Threads
    PRIVATE takt::options)
# 32-bit Linux (Android needs a 64-bit ABI, above): a 64-bit time_t and off_t through glibc's switches (_TIME_BITS
# needs glibc 2.34 or later; the headers check the sizes), and on x86 SSE2 floating point, so that double arithmetic
# is IEEE binary64 as on the 64-bit targets (x87's 80-bit intermediates would change results and break exact
# algorithms such as TwoSum). PUBLIC: every user of the headers must see the same types and arithmetic.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_definitions(takt-base PUBLIC _FILE_OFFSET_BITS=64 _TIME_BITS=64)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(i.86|x86|x86_64|AMD64)$")
        target_compile_options(takt-base PUBLIC -msse2 -mfpmath=sse)
    endif()
endif()

add_library(takt
    src/app/unit.cpp
    src/app/unit_manager.cpp
    src/task/task.cpp
    src/task/task_executor.cpp
    src/task/task_scheduler.cpp)
add_library(takt::takt ALIAS takt)
set_target_properties(takt PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
# The include root, the language standard and the threads library come from takt-base.
target_link_libraries(takt
    PUBLIC takt::base
    PRIVATE takt::options)

# takt-net: where the system has an HTTPS library (see TAKT_BUILD_NET).
set(TAKT_NET_AVAILABLE OFF)
if(NOT (TAKT_BUILD_NET STREQUAL "OFF"))
    if(WIN32)
        set(TAKT_NET_AVAILABLE ON)
    elseif(NOT (ANDROID OR IOS))
        if(TAKT_BUILD_NET STREQUAL "ON")
            find_package(CURL REQUIRED)
        else()
            find_package(CURL QUIET)
        endif()
        if(CURL_FOUND)
            set(TAKT_NET_AVAILABLE ON)
        endif()
    elseif(TAKT_BUILD_NET STREQUAL "ON")
        message(FATAL_ERROR "takt-net needs libcurl or WinHTTP: Android and iOS have neither")
    endif()
endif()
if(TAKT_NET_AVAILABLE)
    add_library(takt-net
        src/net/http_client.cpp
        src/net/http_transport.cpp)
    if(WIN32)
        target_sources(takt-net PRIVATE src/net/http_client_win32.cpp)
        target_link_libraries(takt-net PRIVATE winhttp)
    else()
        target_sources(takt-net PRIVATE src/net/http_client_curl.cpp)
        target_link_libraries(takt-net PRIVATE CURL::libcurl)
    endif()
    add_library(takt::net ALIAS takt-net)
    set_target_properties(takt-net PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    target_link_libraries(takt-net
        PUBLIC takt::base
        PRIVATE takt::options)
endif()
message(STATUS "takt-net (HTTPS client): ${TAKT_NET_AVAILABLE}")

if(TAKT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(TAKT_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(TAKT_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()

if(TAKT_HEMMWERK)
    # What the gate checks as code that ships. The examples are part of it because a library alone has no program and no
    # thread for the gate to look at.
    add_custom_target(product DEPENDS takt-base takt rt_periodic_loop latency_bench unit_application cli_tool)
endif()

if(TAKT_INSTALL)
    include(CMakePackageConfigHelpers)

    set(TAKT_INSTALL_TARGETS takt-base takt takt_options)
    set_target_properties(takt-base PROPERTIES EXPORT_NAME base)
    set_target_properties(takt PROPERTIES EXPORT_NAME takt)
    set_target_properties(takt_options PROPERTIES EXPORT_NAME options)
    if(TAKT_NET_AVAILABLE)
        list(APPEND TAKT_INSTALL_TARGETS takt-net)
        set_target_properties(takt-net PROPERTIES EXPORT_NAME net)
    endif()

    install(TARGETS ${TAKT_INSTALL_TARGETS}
        EXPORT taktTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/include/takt/core/version.hpp
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/takt/core)
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})

    # The installed takt-net links libcurl where it was built with it (Windows uses winhttp).
    if(TAKT_NET_AVAILABLE AND NOT WIN32)
        set(TAKT_CONFIG_NEEDS_CURL ON)
    else()
        set(TAKT_CONFIG_NEEDS_CURL OFF)
    endif()
    configure_package_config_file(
        cmake/taktConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/taktConfig.cmake
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/takt)
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/taktConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/taktConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/taktConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/takt)
    install(EXPORT taktTargets
        FILE taktTargets.cmake
        NAMESPACE takt::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/takt)
endif()
