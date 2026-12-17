cmake_minimum_required(VERSION 3.24)
project(CSharpBridge LANGUAGES CXX)
if(NOT MSVC OR NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT MSVC_CXX_ARCHITECTURE_ID MATCHES "^(x64|X64|AMD64)$")
  message(FATAL_ERROR "Use an x64 MSVC developer shell.")
endif()
# Microsoft's static libnethost uses the release static CRT.
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
add_compile_options(/utf-8)
find_program(DOTNET dotnet REQUIRED)
get_filename_component(dotnet_root "${DOTNET}" DIRECTORY)
file(GLOB packs LIST_DIRECTORIES TRUE
  "${dotnet_root}/packs/Microsoft.NETCore.App.Host.win-x64/10.*/runtimes/win-x64/native")
if(NOT packs)
  message(FATAL_ERROR "The Windows x64 .NET 10 SDK hosting pack is missing. Set DOTNET to its dotnet.exe.")
endif()
list(SORT packs COMPARE NATURAL ORDER DESCENDING)
list(GET packs 0 native)
add_library(CSharpBridge MODULE bridge.cpp)
set_target_properties(CSharpBridge PROPERTIES PREFIX "" SUFFIX ".asi")
target_compile_definitions(CSharpBridge PRIVATE NETHOST_USE_AS_STATIC)
target_include_directories(CSharpBridge PRIVATE ../../include "${native}")
target_link_libraries(CSharpBridge PRIVATE "${native}/libnethost.lib")

# A local empty feed and the SDK's reference packs are sufficient. All managed
# intermediate files, caches and outputs stay under the out-of-source build.
set(feed "${CMAKE_CURRENT_BINARY_DIR}/empty-feed")
file(MAKE_DIRECTORY "${feed}")
add_custom_target(csharp_sidecars ALL
  COMMAND ${CMAKE_COMMAND} -E env
    "DOTNET_CLI_HOME=${CMAKE_CURRENT_BINARY_DIR}/dotnet"
    "NUGET_PACKAGES=${CMAKE_CURRENT_BINARY_DIR}/packages"
    DOTNET_NOLOGO=1 DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_GENERATE_ASPNET_CERTIFICATE=false
    DOTNET_CLI_WORKLOAD_UPDATE_NOTIFY_DISABLE=1
    "${DOTNET}" build "${CMAKE_CURRENT_SOURCE_DIR}/CSharpBridge.Managed.csproj"
    --configuration Release --disable-build-servers --source "${feed}"
    "-p:BaseIntermediateOutputPath=${CMAKE_CURRENT_BINARY_DIR}/obj/"
    "-p:UseSharedCompilation=false" --output "$<TARGET_FILE_DIR:CSharpBridge>"
  DEPENDS CSharpBridge VERBATIM)

include(CTest)
if(BUILD_TESTING)
  add_executable(test_csharp ../lua/offline.cpp)
  target_include_directories(test_csharp PRIVATE ../../include)
  target_compile_definitions(test_csharp PRIVATE TEST_MANAGED)
  add_dependencies(test_csharp csharp_sidecars)
  add_test(NAME csharp_lifecycle COMMAND test_csharp "$<TARGET_FILE:CSharpBridge>")
  set_tests_properties(csharp_lifecycle PROPERTIES TIMEOUT 30)
endif()
