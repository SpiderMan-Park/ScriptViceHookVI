# The manifest is shared by the compiler and source packager. No filesystem glob
# may add a local developer file to the public resource.
set(manifest "${PROJECT_SOURCE_DIR}/cmake/sources.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
file(STRINGS "${manifest}" SHVI_DISTRIBUTION ENCODING UTF-8)
set(SHVI_ARCHIVE "${PROJECT_BINARY_DIR}/corresponding-source.zip")
set(SHVI_RC_FILE "${PROJECT_BINARY_DIR}/generated/library.rc")
configure_file(resources/build_version.h.in generated/build_version.h @ONLY)
configure_file(resources/library.rc.in generated/library.rc.configured @ONLY)

add_custom_command(
    OUTPUT "${SHVI_ARCHIVE}" "${SHVI_RC_FILE}"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/pack_sources.py" "${SHVI_ARCHIVE}"
    COMMAND "${CMAKE_COMMAND}" -E copy
            "${PROJECT_BINARY_DIR}/generated/library.rc.configured" "${SHVI_RC_FILE}"
    DEPENDS ${SHVI_DISTRIBUTION} "${PROJECT_BINARY_DIR}/generated/library.rc.configured"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Packing the offline source archive and license resources"
    VERBATIM)
add_custom_target(shvi_resources DEPENDS "${SHVI_ARCHIVE}" "${SHVI_RC_FILE}")
