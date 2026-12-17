# A plugin using the function table needs only this target and the public headers.
add_library(shvi_sdk INTERFACE)
add_library(ScriptViceHookVI::sdk ALIAS shvi_sdk)
target_include_directories(shvi_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
