# Each vendored dependency has its own include boundary and license.
add_library(mh STATIC
    minhook/src/buffer.c
    minhook/src/hook.c
    minhook/src/trampoline.c
    minhook/src/hde/hde64.c)
target_include_directories(mh SYSTEM PUBLIC minhook/include)

add_library(gui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_dx12.cpp)
target_include_directories(gui SYSTEM PUBLIC imgui imgui/backends)
target_compile_definitions(gui PUBLIC IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS IMGUI_DISABLE_OBSOLETE_FUNCTIONS)

add_library(shvi_vise INTERFACE)
target_include_directories(shvi_vise SYSTEM INTERFACE vise/include)

# Game-specific resource adapter only. Do not build the VISE host or plugin.
add_library(scarlett_resources STATIC
    scarlett_resources/fidevice_hook.cpp
    scarlett_resources/stream_hook.cpp)
target_include_directories(scarlett_resources SYSTEM PUBLIC scarlett_resources)
