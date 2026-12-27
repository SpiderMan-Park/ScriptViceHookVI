# Our optional ABI-only import library lives next to direct-import plugins,
# never in the runner's root. It starts no second game runtime.
set(bridge_manifest "${PROJECT_SOURCE_DIR}/src/core/vice_exports.inc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${bridge_manifest}")
add_library(ShviViceApi SHARED "${PROJECT_SOURCE_DIR}/compat/anchor.cpp")
set_property(SOURCE compat/anchor.cpp APPEND PROPERTY OBJECT_DEPENDS "${bridge_manifest}")
set_target_properties(ShviViceApi PROPERTIES OUTPUT_NAME "ViceHook" RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/compat")
target_compile_options(ShviViceApi PRIVATE /W4 /WX /GS)
target_link_options(ShviViceApi PRIVATE /NOENTRY /NODEFAULTLIB /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /INCREMENTAL:NO /Brepro)
add_dependencies(ScriptHookVI ShviViceApi)
install(TARGETS ShviViceApi RUNTIME DESTINATION shvi/plugins COMPONENT Compatibility EXCLUDE_FROM_ALL)

# A VISE callback guest, NOT a second automatic loader. It lives beside
# the unchanged official ViceHook.dll; its private service lives below it.
add_library(ScriptViceBridge MODULE compat/vice_guest.cpp)
target_include_directories(ScriptViceBridge PRIVATE third_party/vise/include)
target_compile_options(ScriptViceBridge PRIVATE /W4 /WX /GS /guard:cf)
target_link_options(ScriptViceBridge PRIVATE /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /guard:cf /INCREMENTAL:NO /Brepro)
set_target_properties(ScriptViceBridge PROPERTIES PREFIX "" SUFFIX ".asi")
add_dependencies(ScriptHookVI ScriptViceBridge)
