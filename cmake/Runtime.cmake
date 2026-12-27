# Tests link the static runtime without attaching the DLL to their processes.
# Keep the registration code and exported entry points in one translation unit.
set(runtime_sources ${SHVI_DISTRIBUTION})
list(FILTER runtime_sources INCLUDE REGEX "^src/.*[.]cpp$")
list(REMOVE_ITEM runtime_sources src/core/core_main.cpp)
add_library(runtime STATIC ${runtime_sources})
# Recompile the public adapters even when localized include output is
# unavailable to the build tool.
foreach(entry IN LISTS SHVI_DISTRIBUTION)
    if(entry MATCHES "^sdk/include/shvi/.*[.]h(pp)?$")
        set_property(SOURCE src/core/sdk_adapters.cpp APPEND PROPERTY
            OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/${entry}")
    endif()
endforeach()
# Localized MSVC include scanning may miss the shared frame layout.
set_property(SOURCE ${runtime_sources} APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/engine/draw.h"
    "${PROJECT_SOURCE_DIR}/src/core/overlay_d3d12.h")
target_include_directories(runtime PUBLIC src "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(runtime PUBLIC
    ScriptViceHookVI::sdk shvi_vise mh gui
    shell32 xinput xaudio2 d3d12 dxgi d3dcompiler windowscodecs ole32 user32 gdi32)
target_compile_options(runtime PRIVATE /W4)
set_property(SOURCE src/games/gta6/gta6_profile.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/games/gta6/story_bindings.inc"
    "${PROJECT_SOURCE_DIR}/src/games/gta6/vehicle_identity.inc"
    "${PROJECT_SOURCE_DIR}/third_party/story/wallet.h"
    "${PROJECT_SOURCE_DIR}/third_party/story/mission.h"
    "${PROJECT_SOURCE_DIR}/third_party/story/inventory.inc"
    "${PROJECT_SOURCE_DIR}/third_party/story/options.inc"
    "${PROJECT_SOURCE_DIR}/third_party/story/scenes.inc"
    "${PROJECT_SOURCE_DIR}/third_party/story/plate.inc")
set_property(SOURCE src/core/overlay_d3d12.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/core/motion_blur.inc"
    "${PROJECT_SOURCE_DIR}/src/engine/draw.h")
# Rebuild the catalog on localized toolchains where Ninja misses includes.
set_property(SOURCE src/core/mount_service.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/core/asset_folders.inc"
    "${PROJECT_SOURCE_DIR}/src/core/game_mount_policy.h")
set_property(SOURCE src/core/game_mount.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/core/game_mount_policy.h"
    "${PROJECT_SOURCE_DIR}/src/core/game_mount_session.h")
target_link_libraries(runtime PRIVATE scarlett_resources)
source_group(TREE "${PROJECT_SOURCE_DIR}/src" FILES ${runtime_sources})

add_library(ScriptHookVI SHARED src/core/core_main.cpp "${SHVI_RC_FILE}")
set_property(SOURCE src/core/core_main.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_BINARY_DIR}/generated/build_version.h" "${SHVI_ARCHIVE}")
add_dependencies(ScriptHookVI shvi_resources)
target_link_libraries(ScriptHookVI PRIVATE runtime)
target_compile_options(ScriptHookVI PRIVATE /W4)
target_link_options(ScriptHookVI PRIVATE
    /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /OPT:ICF /OPT:REF /INCREMENTAL:NO /Brepro)
install(TARGETS ScriptHookVI RUNTIME DESTINATION . COMPONENT Runtime)
