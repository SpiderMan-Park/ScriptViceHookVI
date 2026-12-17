# Opt-in integration test. Both paths must be trusted, locally reviewed sources.
# Read metadata only. The external projects' build scripts are not included.
set(SHVI_DUET_SOURCE "" CACHE PATH "DUET source directory containing src/loader.cpp")
set(SHVI_DUET_VISE_INCLUDE "" CACHE PATH "VISE include directory for the DUET loader")
if(NOT SHVI_DUET_SOURCE AND NOT SHVI_DUET_VISE_INCLUDE)
    return()
endif()
if(NOT SHVI_DUET_SOURCE OR NOT SHVI_DUET_VISE_INCLUDE)
    message(FATAL_ERROR "Set both SHVI_DUET_SOURCE and SHVI_DUET_VISE_INCLUDE for the optional DUET test.")
endif()

foreach(entry IN ITEMS CMakeLists.txt src/loader.cpp src/packs/catalog.hpp src/packs/io.hpp src/packs/json.hpp)
    if(NOT EXISTS "${SHVI_DUET_SOURCE}/${entry}")
        message(FATAL_ERROR "Missing DUET test input: ${entry}")
    endif()
endforeach()
foreach(entry IN ITEMS vise.h vise.hpp)
    if(NOT EXISTS "${SHVI_DUET_VISE_INCLUDE}/${entry}")
        message(FATAL_ERROR "Missing VISE header for DUET: ${entry}")
    endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${SHVI_DUET_SOURCE}/CMakeLists.txt" "${SHVI_DUET_VISE_INCLUDE}/vise.h")
file(STRINGS "${SHVI_DUET_SOURCE}/CMakeLists.txt" duet_project REGEX "^project\\(DUET VERSION ")
if(NOT duet_project MATCHES "VERSION ([0-9]+\\.[0-9]+\\.[0-9]+)[ )]")
    message(FATAL_ERROR "Cannot identify the DUET loader version")
endif()
set(duet_version "${CMAKE_MATCH_1}")

# Build the loader alone against its own SDK. Never build the editor or its UI.
add_library(duet_test_asi MODULE "${SHVI_DUET_SOURCE}/src/loader.cpp")
target_include_directories(duet_test_asi PRIVATE "${SHVI_DUET_VISE_INCLUDE}" "${SHVI_DUET_SOURCE}/src")
target_compile_definitions(duet_test_asi PRIVATE DUET_VERSION="${duet_version}")
# loader.cpp defines both macros locally before including the Windows headers.
target_compile_options(duet_test_asi PRIVATE /UWIN32_LEAN_AND_MEAN /UNOMINMAX)
target_link_libraries(duet_test_asi PRIVATE bcrypt)
set_target_properties(duet_test_asi PROPERTIES PREFIX "" SUFFIX ".asi")

add_library(duet_test_stub MODULE duet_stub.cpp)
target_link_libraries(duet_test_stub PRIVATE shvi_vise)
set_target_properties(duet_test_stub PROPERTIES PREFIX "")

add_executable(duet_loader_test duet_loader.cpp "${SHVI_RC_FILE}")
option(SHVI_DUET_CHECK_CORE "Test the reviewed DUET 2.2.3 host check and named native IDs" OFF)
if(SHVI_DUET_CHECK_CORE)
    set(probe "${CMAKE_CURRENT_BINARY_DIR}/duet_contract.cpp")
    add_custom_command(OUTPUT "${probe}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/duet_contract.py"
                "${SHVI_DUET_SOURCE}/src" "${probe}"
        DEPENDS duet_contract.py "${SHVI_DUET_SOURCE}/src/plugin.cpp"
                "${SHVI_DUET_SOURCE}/src/engine/game_api.inc"
        VERBATIM)
    target_sources(duet_loader_test PRIVATE "${probe}")
    target_compile_definitions(duet_loader_test PRIVATE SHVI_DUET_CHECK_CORE)
    set_property(SOURCE "${probe}" APPEND PROPERTY INCLUDE_DIRECTORIES "${SHVI_DUET_VISE_INCLUDE}")
endif()
target_link_libraries(duet_loader_test PRIVATE runtime)
add_dependencies(duet_loader_test duet_test_asi duet_test_stub shvi_resources)
set_property(SOURCE duet_loader.cpp APPEND PROPERTY OBJECT_DEPENDS "${PROJECT_BINARY_DIR}/generated/build_version.h")
target_compile_definitions(duet_loader_test PRIVATE
    SHVI_DUET_TEST_VERSION="${duet_version}"
    SHVI_DUET_TEST_ASI=L"$<TARGET_FILE_NAME:duet_test_asi>"
    SHVI_DUET_TEST_STUB=L"$<TARGET_FILE_NAME:duet_test_stub>")
add_test(NAME duet_loader COMMAND duet_loader_test)
set_tests_properties(duet_loader PROPERTIES TIMEOUT 30)
