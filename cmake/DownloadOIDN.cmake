set(OIDN_VERSION "2.5.1")

# Define the "Permanent" location
set(OIDN_INSTALL_DIR "${CMAKE_SOURCE_DIR}/ext/oidn")

# Logic to pick the correct archive (Windows vs Linux)
if(WIN32)
    set(OIDN_ARCHIVE "oidn-${OIDN_VERSION}.x64.windows.zip")
    set(OIDN_SHA256 "f11f91bc072a5e3a564515724cb72ab8fcfbc445c84a84c197ff9b16cc01396f")
else()
    set(OIDN_ARCHIVE "oidn-${OIDN_VERSION}.x86_64.linux.tar.gz")
    set(OIDN_SHA256 "743c3e2aff8c220d5d70fe6cb970fb3d36f2702d2693c61d1d148e404cf37cd6")
endif()

set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/${OIDN_ARCHIVE}")

# Check which version is installed, if any
set(OIDN_INSTALLED_VERSION "none")
set(OIDN_CONFIG_HEADER "${OIDN_INSTALL_DIR}/include/OpenImageDenoise/config.h")
if(EXISTS "${OIDN_CONFIG_HEADER}")
    file(STRINGS "${OIDN_CONFIG_HEADER}" OIDN_VERSION_LINE
         REGEX "^#define OIDN_VERSION_STRING ")
    if(OIDN_VERSION_LINE MATCHES "\"([^\"]+)\"")
        set(OIDN_INSTALLED_VERSION "${CMAKE_MATCH_1}")
    endif()
endif()

if(OIDN_INSTALLED_VERSION STREQUAL OIDN_VERSION)
    message(STATUS "OIDN ${OIDN_VERSION} found locally in ${OIDN_INSTALL_DIR}. Skipping download.")
else()
    message(STATUS "Installed OIDN version: ${OIDN_INSTALLED_VERSION}. Downloading v${OIDN_VERSION}...")

    set(OIDN_STAGING_DIR "${CMAKE_BINARY_DIR}/oidn-download")
    file(REMOVE_RECURSE "${OIDN_STAGING_DIR}")
    file(DOWNLOAD "${OIDN_URL}" "${OIDN_STAGING_DIR}/${OIDN_ARCHIVE}"
         EXPECTED_HASH SHA256=${OIDN_SHA256}
         TLS_VERIFY ON)
    file(ARCHIVE_EXTRACT INPUT "${OIDN_STAGING_DIR}/${OIDN_ARCHIVE}"
         DESTINATION "${OIDN_STAGING_DIR}/extracted")
    file(GLOB OIDN_EXTRACTED_DIR "${OIDN_STAGING_DIR}/extracted/oidn-*")
    if(NOT EXISTS "${OIDN_EXTRACTED_DIR}/include/OpenImageDenoise/oidn.h")
        message(FATAL_ERROR "Unexpected contents in ${OIDN_ARCHIVE}")
    endif()

    # Only replace the old version once the new one is complete. If the folder
    # is a link to another checkout, this removes the link and not its target.
    if(IS_SYMLINK "${OIDN_INSTALL_DIR}")
        file(REMOVE "${OIDN_INSTALL_DIR}")
    else()
        file(REMOVE_RECURSE "${OIDN_INSTALL_DIR}")
    endif()
    file(COPY "${OIDN_EXTRACTED_DIR}/" DESTINATION "${OIDN_INSTALL_DIR}")
    file(REMOVE_RECURSE "${OIDN_STAGING_DIR}")
endif()

# Now find the package using the location we just ensured exists
set(OpenImageDenoise_ROOT "${OIDN_INSTALL_DIR}")
find_package(OpenImageDenoise ${OIDN_VERSION} EXACT REQUIRED)
