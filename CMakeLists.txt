cmake_minimum_required(VERSION 3.24)
project(ScriptHookVI VERSION 0.8.1.2 LANGUAGES C CXX RC)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Use the x64 MSVC developer environment.")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/permissive-> $<$<COMPILE_LANGUAGE:CXX>:/bigobj>)
add_library(mh STATIC minhook/src/buffer.c minhook/src/hook.c minhook/src/trampoline.c minhook/src/hde/hde64.c)
target_include_directories(mh PUBLIC minhook/include)
add_library(gui STATIC imgui/imgui.cpp imgui/imgui_draw.cpp imgui/imgui_tables.cpp imgui/imgui_widgets.cpp imgui/backends/imgui_impl_dx12.cpp)
target_include_directories(gui PUBLIC imgui imgui/backends)
target_compile_definitions(gui PUBLIC IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
add_library(runtime STATIC
  src/core/log.cpp src/core/pe.cpp src/core/pattern.cpp src/core/crossmap.cpp
  src/core/invoker.cpp src/core/fiber_scheduler.cpp src/core/online_guard.cpp
  src/core/probes.cpp src/core/denylist.cpp src/core/native_table.cpp src/core/trampoline.cpp
  src/core/title_finder.cpp src/core/hot_reload.cpp src/core/input_block.cpp
  src/engine/draw.cpp src/engine/notify.cpp src/games/gta6/gta6_profile.cpp
  src/core/overlay_d3d12.cpp src/core/overlay_vtables.cpp src/core/builtin.cpp src/core/scope.cpp)
target_include_directories(runtime PUBLIC src sdk/include)
target_link_libraries(runtime PUBLIC mh gui shell32 d3d12 dxgi d3dcompiler windowscodecs ole32 user32 gdi32)
target_compile_options(runtime PRIVATE /W4)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE source_files CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" src/* sdk/* minhook/* imgui/* data/*)
set(archive "${CMAKE_CURRENT_BINARY_DIR}/corresponding-source.zip")
add_custom_command(OUTPUT "${archive}" COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pack.py" "${archive}"
  DEPENDS ${source_files} CMakeLists.txt library.rc.in pack.py LICENSE NOTICE.txt VERBATIM)
configure_file(library.rc.in library.rc @ONLY)
set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/library.rc" PROPERTY OBJECT_DEPENDS "${archive}")
add_library(ScriptHookVI SHARED src/core/core_main.cpp "${CMAKE_CURRENT_BINARY_DIR}/library.rc" "${archive}")
target_link_libraries(ScriptHookVI PRIVATE runtime)
target_compile_options(ScriptHookVI PRIVATE /W4)
target_link_options(ScriptHookVI PRIVATE /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /OPT:ICF /OPT:REF /INCREMENTAL:NO)
option(SHVI_DEV "Build optional local regression tests alongside a source checkout" OFF)
if(SHVI_DEV)
  enable_testing()
  include(../dev.cmake)
endif()

