# Run these fixtures with CTest from a Windows x64 build tree.
# Test executables and the one mock ASI stay under the build directory.
set(shvi_test_sdk "${PROJECT_SOURCE_DIR}/sdk/include")
set(shvi_test_src "${PROJECT_SOURCE_DIR}/src")
set(shvi_test_stage "${CMAKE_CURRENT_BINARY_DIR}/dual/$<CONFIG>")

add_test(NAME distribution
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/verify_package.py"
            $<TARGET_FILE:ScriptHookVI>)

add_executable(shvi_tests core.cpp)
target_include_directories(shvi_tests PRIVATE "${shvi_test_src}" "${shvi_test_src}/core" "${shvi_test_sdk}")
target_compile_definitions(shvi_tests PRIVATE SHVI_TABLE_W=L"${PROJECT_SOURCE_DIR}/data/vi.json")
target_link_libraries(shvi_tests PRIVATE runtime)
add_test(NAME core COMMAND shvi_tests)
set_tests_properties(core PROPERTIES TIMEOUT 120)

add_executable(shvi_overlay_warp overlay/warp_test.cpp)
target_link_libraries(shvi_overlay_warp PRIVATE runtime)
foreach(mode IN ITEMS early late fp16 fault drawfault closefault disable stale recreate image)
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
set_tests_properties(profile_fixture PROPERTIES TIMEOUT 30)

add_executable(larp_layout boot.cpp)
set_target_properties(larp_layout PROPERTIES
    OUTPUT_NAME larp
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/layout/$<CONFIG>/bin")
add_dependencies(larp_layout ScriptHookVI)
add_test(NAME layout COMMAND larp_layout $<TARGET_FILE:ScriptHookVI>)
set_tests_properties(layout PROPERTIES TIMEOUT 30)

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
add_test(NAME stage_mixed COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_FILE:ScriptHookVI> "${shvi_test_stage}/ScriptHookVI.dll")
add_test(NAME mixed_shutdown COMMAND shutdown "${shvi_test_stage}/ScriptHookVI.dll")
set_tests_properties(stage_mixed PROPERTIES FIXTURES_SETUP dual_api TIMEOUT 30)
set_tests_properties(mixed_shutdown PROPERTIES FIXTURES_REQUIRED dual_api TIMEOUT 60)
