cmake_minimum_required(VERSION 3.24)
project(ScriptViceHookVI VERSION 2.0.0 LANGUAGES C CXX RC)
set(SHVI_PRERELEASE "rc.12")

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8
   OR NOT MSVC_CXX_ARCHITECTURE_ID MATCHES "^(x64|X64|AMD64)$")
    message(FATAL_ERROR "Configure from an x64 MSVC developer shell with the Windows SDK.")
endif()
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Use an out-of-source build, for example cmake -S . -B build.")
endif()

option(BUILD_TESTING "Build the offline test suite from a full checkout" OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>
                    $<$<COMPILE_LANGUAGE:CXX>:/permissive->
                    $<$<COMPILE_LANGUAGE:CXX>:/bigobj>)

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
add_subdirectory(sdk)
add_subdirectory(third_party)
include(cmake/Resources.cmake)
include(cmake/Runtime.cmake)
include(cmake/ViceApi.cmake)

if(BUILD_TESTING)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/tests/CMakeLists.txt")
        message(FATAL_ERROR "Tests require a full checkout. Build the embedded sources with BUILD_TESTING=OFF.")
    endif()
    enable_testing()
    add_subdirectory(tests)
endif()
