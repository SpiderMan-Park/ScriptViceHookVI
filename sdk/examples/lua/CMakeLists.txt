cmake_minimum_required(VERSION 3.24)
project(LuaBridge LANGUAGES C CXX)
if(NOT MSVC OR NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT MSVC_CXX_ARCHITECTURE_ID MATCHES "^(x64|X64|AMD64)$")
  message(FATAL_ERROR "Use an x64 MSVC developer shell.")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
add_compile_options(/utf-8)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Only the interpreter and selected built-in libraries are compiled.
set(lua_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua")
set(lua_sources
  lapi.c lauxlib.c lbaselib.c lcode.c lctype.c ldebug.c ldo.c ldump.c
  lfunc.c lgc.c llex.c lmathlib.c lmem.c lobject.c lopcodes.c lparser.c
  lstate.c lstring.c lstrlib.c ltable.c ltablib.c ltm.c lundump.c
  lutf8lib.c lvm.c lzio.c)
list(TRANSFORM lua_sources PREPEND "${lua_dir}/")
add_library(lua_runtime STATIC ${lua_sources})
target_include_directories(lua_runtime PUBLIC "${lua_dir}")

add_library(LuaBridge MODULE bridge.cpp)
set_target_properties(LuaBridge PROPERTIES PREFIX "" SUFFIX ".asi")
target_link_libraries(LuaBridge PRIVATE lua_runtime)
target_include_directories(LuaBridge PRIVATE ../../include)
add_custom_target(lua_sidecars ALL
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/LuaBridge.lua" "$<TARGET_FILE_DIR:LuaBridge>/LuaBridge.lua"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${lua_dir}/LICENSE" "$<TARGET_FILE_DIR:LuaBridge>/Lua-LICENSE.txt"
  DEPENDS LuaBridge VERBATIM)

include(CTest)
if(BUILD_TESTING)
  add_executable(test_lua offline.cpp)
  target_include_directories(test_lua PRIVATE ../../include)
  add_dependencies(test_lua lua_sidecars)
  add_test(NAME lua_lifecycle COMMAND test_lua "$<TARGET_FILE:LuaBridge>")
  add_test(NAME lua_scripts COMMAND test_lua "$<TARGET_FILE:LuaBridge>" --features)
  set_tests_properties(lua_lifecycle lua_scripts PROPERTIES TIMEOUT 15)
endif()
