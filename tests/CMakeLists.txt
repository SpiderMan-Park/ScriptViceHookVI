# Run these fixtures with CTest from a Windows x64 build tree.
# Test executables and the one mock ASI stay under the build directory.
set(shvi_test_sdk "${PROJECT_SOURCE_DIR}/sdk/include")
set(shvi_test_src "${PROJECT_SOURCE_DIR}/src")
set(shvi_test_stage "${CMAKE_CURRENT_BINARY_DIR}/dual/$<CONFIG>")

add_test(NAME distribution
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/verify_package.py"
            $<TARGET_FILE:ScriptHookVI>)

add_executable(optional_natives_test optional_natives_test.cpp)
target_include_directories(optional_natives_test PRIVATE "${shvi_test_src}" "${shvi_test_src}/core" "${shvi_test_sdk}")
add_test(NAME optional_natives COMMAND optional_natives_test)
add_executable(story_controls_test story_controls_test.cpp)
target_include_directories(story_controls_test PRIVATE "${shvi_test_src}")
add_test(NAME story_controls COMMAND story_controls_test)

set_property(SOURCE core.cpp overlay/warp_test.cpp plugin_menu_test.cpp dll_offline.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/engine/draw.h" "${PROJECT_SOURCE_DIR}/src/core/plugin_menu.h"
    "${PROJECT_SOURCE_DIR}/src/core/plugin_sound.h" "${shvi_test_sdk}/shvi/sound.h"
    "${shvi_test_sdk}/shvi/menu.h" "${shvi_test_sdk}/shvi/controls.h" "${shvi_test_sdk}/shvi/canvas.h")
add_executable(plugin_menu_test plugin_menu_test.cpp)
target_include_directories(plugin_menu_test PRIVATE "${shvi_test_src}" "${shvi_test_sdk}")
add_test(NAME menu_registry COMMAND plugin_menu_test)

add_executable(shvi_tests core.cpp)
target_include_directories(shvi_tests PRIVATE "${shvi_test_src}" "${shvi_test_src}/core" "${shvi_test_sdk}")
target_compile_definitions(shvi_tests PRIVATE SHVI_TABLE_W=L"${PROJECT_SOURCE_DIR}/data/vi.json")
target_link_libraries(shvi_tests PRIVATE runtime)
add_test(NAME core COMMAND shvi_tests)
set_tests_properties(core PROPERTIES TIMEOUT 120)

add_executable(shvi_overlay_warp overlay/warp_test.cpp)
target_link_libraries(shvi_overlay_warp PRIVATE runtime)
foreach(mode IN ITEMS early late fp16 fault drawfault closefault disable stale recreate image hud)
    add_test(NAME warp_${mode} COMMAND shvi_overlay_warp ${mode})
    set_tests_properties(warp_${mode} PROPERTIES TIMEOUT 120 RESOURCE_LOCK shvi_warp)
endforeach()

# The lifetime and idle tests obtain every DLL reference explicitly.
# Linking the import library into either process would mask reference leaks.
add_executable(dll_offline dll_offline.cpp)
target_include_directories(dll_offline PRIVATE "${shvi_test_sdk}" "${PROJECT_BINARY_DIR}/generated")
add_dependencies(dll_offline ScriptHookVI)
add_test(NAME dll_offline COMMAND dll_offline $<TARGET_FILE:ScriptHookVI>)

add_executable(module_lifetime module_lifetime.cpp)
target_include_directories(module_lifetime PRIVATE "${shvi_test_src}")
target_link_libraries(module_lifetime PRIVATE shell32)
add_dependencies(module_lifetime ScriptHookVI)
add_test(NAME module_lifetime COMMAND module_lifetime $<TARGET_FILE:ScriptHookVI>)
set_tests_properties(dll_offline module_lifetime PROPERTIES TIMEOUT 90)

# Test the real dispatch code with an in-process profile and the production catalog.
# The parent owns the custom command that writes the archive referenced by the RC file.
add_executable(pipeline pipeline.cpp "${SHVI_RC_FILE}")
set_property(SOURCE "${SHVI_RC_FILE}" APPEND PROPERTY OBJECT_DEPENDS "${SHVI_ARCHIVE}")
add_dependencies(pipeline shvi_resources)
target_link_libraries(pipeline PRIVATE runtime)
add_test(NAME profile_fixture COMMAND pipeline)
add_test(NAME guest_contract COMMAND pipeline guest)
set_tests_properties(guest_contract PROPERTIES TIMEOUT 60 RESOURCE_LOCK shvi_warp)
set_tests_properties(profile_fixture PROPERTIES TIMEOUT 30)

add_executable(session_probe_checks session_probe.cpp)
target_link_libraries(session_probe_checks PRIVATE ScriptViceHookVI::sdk)
add_test(NAME session_probe COMMAND session_probe_checks)
set(probe_source "${PROJECT_SOURCE_DIR}/sdk/examples/native/SessionProbe")
add_library(probe_asi MODULE "${probe_source}.cpp")
target_link_libraries(probe_asi PRIVATE ScriptViceHookVI::sdk)
set_target_properties(probe_asi PROPERTIES PREFIX "" SUFFIX ".asi" OUTPUT_NAME SessionProbe)
# The SDK looks up the service table by module name. Keep this synthetic
# profile isolated from the player DLL and out of the package manifests.
add_library(session_fixture MODULE pipeline.cpp "${SHVI_RC_FILE}")
target_compile_definitions(session_fixture PRIVATE SHVI_SESSION_DRIVER)
target_link_libraries(session_fixture PRIVATE runtime)
set_target_properties(session_fixture PROPERTIES PREFIX "" OUTPUT_NAME ScriptHookVI
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/synthetic/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/synthetic/$<CONFIG>")
add_dependencies(session_fixture shvi_resources probe_asi)
add_test(NAME reject_synthetic_runtime COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/check_fixture.py" $<TARGET_FILE:session_fixture>)
foreach(family IN ITEMS larp vodka darner victory)
    add_test(NAME session_${family} COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/session_driver.py" ${family}
        $<TARGET_FILE:session_fixture> $<TARGET_FILE:probe_asi> "${probe_source}.shvi.json")
endforeach()
set_property(SOURCE pipeline.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/session_pipeline.inc")
set_property(SOURCE session_probe.cpp APPEND PROPERTY OBJECT_DEPENDS "${probe_source}.cpp")

add_executable(larp_layout boot.cpp)
set_target_properties(larp_layout PROPERTIES
    OUTPUT_NAME larp
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/layout/$<CONFIG>/bin")
add_dependencies(larp_layout ScriptHookVI)
add_test(NAME layout COMMAND larp_layout $<TARGET_FILE:ScriptHookVI>)
set_tests_properties(layout PROPERTIES TIMEOUT 30)
add_executable(larp_safe boot.cpp)
set_target_properties(larp_safe PROPERTIES OUTPUT_NAME larp
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/safe/$<CONFIG>/bin")
add_dependencies(larp_safe ScriptHookVI)
add_test(NAME player_safe_mode COMMAND larp_safe $<TARGET_FILE:ScriptHookVI> safe)
set_tests_properties(player_safe_mode PROPERTIES TIMEOUT 30)
add_test(NAME runner_boot COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/runner_boot.py" $<TARGET_FILE:larp_layout> $<TARGET_FILE:ScriptHookVI>)
set_tests_properties(runner_boot PROPERTIES TIMEOUT 90)

# The fixture imports direct entry points and also receives a C ABI table.
# It requires a marker exported only by the synthetic shutdown host.
add_library(mixed MODULE mixed.cpp)
target_include_directories(mixed PRIVATE "${shvi_test_sdk}")
target_link_libraries(mixed PRIVATE ScriptHookVI)
set_target_properties(mixed PROPERTIES
    PREFIX "" SUFFIX ".asi"
    LIBRARY_OUTPUT_DIRECTORY "${shvi_test_stage}/ScriptHookVI/plugins"
    RUNTIME_OUTPUT_DIRECTORY "${shvi_test_stage}/ScriptHookVI/plugins")
add_executable(shutdown shutdown.cpp)
target_include_directories(shutdown PRIVATE "${shvi_test_sdk}" "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(shutdown PRIVATE shvi_vise)
add_dependencies(shutdown mixed)
set(plain_root "${CMAKE_CURRENT_BINARY_DIR}/plain/$<CONFIG>")
add_library(plain_asi MODULE plain.cpp)
target_link_libraries(plain_asi PRIVATE ScriptHookVI)
set_target_properties(plain_asi PROPERTIES PREFIX "" SUFFIX ".asi" OUTPUT_NAME plain
    RUNTIME_OUTPUT_DIRECTORY "${plain_root}/ScriptHookVI/plugins"
    LIBRARY_OUTPUT_DIRECTORY "${plain_root}/ScriptHookVI/plugins")
add_dependencies(shutdown plain_asi)
add_test(NAME stage_plain COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_FILE:ScriptHookVI> "${plain_root}/ScriptHookVI.dll")
add_test(NAME direct_asi COMMAND shutdown "${plain_root}/ScriptHookVI.dll" plain)
set_tests_properties(stage_plain PROPERTIES FIXTURES_SETUP plain_import TIMEOUT 30)
set_tests_properties(direct_asi PROPERTIES FIXTURES_REQUIRED plain_import TIMEOUT 30)
add_test(NAME stage_mixed COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_FILE:ScriptHookVI> "${shvi_test_stage}/ScriptHookVI.dll")
add_test(NAME mixed_shutdown COMMAND shutdown "${shvi_test_stage}/ScriptHookVI.dll")
set_tests_properties(stage_mixed PROPERTIES FIXTURES_SETUP dual_api TIMEOUT 30)
set_tests_properties(mixed_shutdown PROPERTIES FIXTURES_REQUIRED dual_api TIMEOUT 60)

add_executable(plugin_plan_tests plugin_plan.cpp)
target_link_libraries(plugin_plan_tests PRIVATE runtime)
add_test(NAME plugin_manifests COMMAND plugin_plan_tests)

add_library(guest_fixture MODULE guest.cpp)
target_link_libraries(guest_fixture PRIVATE shvi_vise ScriptViceHookVI::sdk)
add_library(service_fixture MODULE service_plugin.cpp)
target_link_libraries(service_fixture PRIVATE ScriptViceHookVI::sdk)
set_target_properties(guest_fixture service_fixture PROPERTIES PREFIX "" SUFFIX ".asi")
add_executable(service_host service_host.cpp)
target_include_directories(service_host PRIVATE "${shvi_test_src}")
target_link_libraries(service_host PRIVATE ScriptViceHookVI::sdk psapi)
add_dependencies(service_host ScriptHookVI guest_fixture service_fixture)
add_test(NAME service_host COMMAND service_host $<TARGET_FILE:ScriptHookVI>
    $<TARGET_FILE:service_fixture> $<TARGET_FILE:guest_fixture>)
set_tests_properties(service_host plugin_manifests PROPERTIES TIMEOUT 45)
add_test(NAME host_endurance COMMAND service_host $<TARGET_FILE:ScriptHookVI>
    $<TARGET_FILE:service_fixture> $<TARGET_FILE:guest_fixture> 2)
set_tests_properties(host_endurance PROPERTIES TIMEOUT 30)

add_executable(resource_service_tests resource_service.cpp)
target_link_libraries(resource_service_tests PRIVATE runtime)
add_test(NAME resource_packs COMMAND resource_service_tests)
add_executable(mount_service_tests mount_service.cpp)
add_executable(game_mount_tests game_mount.cpp)
target_link_libraries(game_mount_tests PRIVATE runtime scarlett_resources)
add_test(NAME game_mount_off COMMAND game_mount_tests)
add_test(NAME loose_mods COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/loose_mods.py" $<TARGET_FILE:ScriptHookVI>
    --router $<TARGET_FILE:game_mount_tests> --scratch "${PROJECT_BINARY_DIR}")
set_tests_properties(loose_mods PROPERTIES TIMEOUT 90)
target_link_libraries(mount_service_tests PRIVATE runtime)
add_test(NAME mount_service COMMAND mount_service_tests)
set_tests_properties(mount_service PROPERTIES TIMEOUT 90)
add_test(NAME mount_roundtrip COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/mount_roundtrip.py" $<TARGET_FILE:ScriptHookVI>)
set_tests_properties(mount_roundtrip PROPERTIES TIMEOUT 60)
set_tests_properties(resource_packs PROPERTIES TIMEOUT 90)

add_test(NAME sdk_checker COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/check_sdk.py" $<TARGET_FILE:service_fixture>
    $<TARGET_FILE:guest_fixture> $<TARGET_FILE:mixed>)
set_tests_properties(sdk_checker PROPERTIES TIMEOUT 30)
add_test(NAME duet_preflight COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/check_duet.py" $<TARGET_FILE:guest_fixture>)
add_test(NAME pack_compiler COMMAND "${Python3_EXECUTABLE}" -B
    "${PROJECT_SOURCE_DIR}/tests/check_packs.py")
set_tests_properties(duet_preflight pack_compiler PROPERTIES TIMEOUT 45)

include(duet_loader.cmake)

# Keep the version consumers in sync even on localized MSVC installations
# whose showIncludes output cannot be decoded by the build tool.
set_property(SOURCE shutdown.cpp dll_offline.cpp pipeline.cpp APPEND PROPERTY
    OBJECT_DEPENDS "${PROJECT_BINARY_DIR}/generated/build_version.h")
