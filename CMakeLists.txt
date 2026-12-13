cmake_minimum_required(VERSION 3.16)

# The library's own version, independent of gdsfmt; NEWS.md records which
# gdsfmt release the engine comes from.
project(CoreArray
    VERSION 1.2.0
    DESCRIPTION "C/C++ engine for CoreArray Genomic Data Structure (GDS) files"
    HOMEPAGE_URL "https://github.com/CoreArray/GDSFormat"
    LANGUAGES CXX C)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(COREARRAY_USE_SYSTEM_ZLIB "Link the system zlib instead of a vendored copy" ON)
option(COREARRAY_USE_SYSTEM_LZ4  "Link the system lz4 instead of a vendored copy"  ON)
option(COREARRAY_USE_SYSTEM_LZMA "Link the system lzma (xz) instead of a vendored copy" ON)
option(BUILD_SHARED_LIBS "Build a shared library (OFF builds a static library)" ON)
option(COREARRAY_WITH_CLOUD "Build cloud (HTTP/S3/GCS/Azure) access; needs libcurl, and OpenSSL except on macOS and Windows" ON)
option(COREARRAY_WITH_GENETICS "Build the readers of SNP GDS (SNPRelate) and SeqArray files" ON)
option(COREARRAY_BUILD_TESTS "Build the tests and examples; run them with ctest" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
file(GLOB COREARRAY_CXX_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB COREARRAY_C_SOURCES   CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")

# The extern "C" wrapper lives in capi/ (NOT src/, which is overwritten by the
# vendor-from-gdsfmt.sh re-sync). It provides the stable C ABI for FFI callers.
set(COREARRAY_CAPI_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/capi/corearray_capi.cpp)

add_library(CoreArray ${COREARRAY_CXX_SOURCES} ${COREARRAY_C_SOURCES} ${COREARRAY_CAPI_SOURCE})
add_library(CoreArray::CoreArray ALIAS CoreArray)

target_include_directories(CoreArray
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/capi>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include/CoreArray)

# Stamp the C-API version with the project version.
set_source_files_properties(${COREARRAY_CAPI_SOURCE} PROPERTIES
    COMPILE_DEFINITIONS "COREARRAY_CAPI_VERSION=\"${PROJECT_VERSION}\"")

# Large-file support; matches the gdsfmt build flags.
target_compile_definitions(CoreArray PUBLIC _FILE_OFFSET_BITS=64)

set_target_properties(CoreArray PROPERTIES
    VERSION   ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
    OUTPUT_NAME CoreArray)

# ---------------------------------------------------------------------------
# Compression backends
#
# The engine selects between vendored and system copies of zlib / lz4 / lzma
# via the COREARRAY_USE_*_EXT macros in dStream.h. Vendored copies are not
# shipped in this repository, so the system libraries are required.
# ---------------------------------------------------------------------------
include(FindPkgConfig)

# zlib
if(COREARRAY_USE_SYSTEM_ZLIB)
    find_package(ZLIB REQUIRED)
    target_link_libraries(CoreArray PUBLIC ZLIB::ZLIB)
    # PUBLIC: the installed dStream.h must also select the system copy, since no
    # vendored zlib headers are shipped alongside the public headers.
    target_compile_definitions(CoreArray PUBLIC COREARRAY_USE_ZLIB_EXT)
else()
    message(FATAL_ERROR "Vendored zlib is not bundled; set COREARRAY_USE_SYSTEM_ZLIB=ON")
endif()

# lz4
if(COREARRAY_USE_SYSTEM_LZ4)
    pkg_check_modules(LZ4 REQUIRED IMPORTED_TARGET liblz4)
    target_link_libraries(CoreArray PUBLIC PkgConfig::LZ4)
    target_compile_definitions(CoreArray PUBLIC COREARRAY_USE_LZ4_EXT)
else()
    message(FATAL_ERROR "Vendored lz4 is not bundled; set COREARRAY_USE_SYSTEM_LZ4=ON")
endif()

# lzma (xz)
if(COREARRAY_USE_SYSTEM_LZMA)
    pkg_check_modules(LZMA REQUIRED IMPORTED_TARGET liblzma)
    target_link_libraries(CoreArray PUBLIC PkgConfig::LZMA)
    target_compile_definitions(CoreArray PUBLIC COREARRAY_USE_LZMA_EXT)
else()
    message(FATAL_ERROR "Vendored lzma is not bundled; set COREARRAY_USE_SYSTEM_LZMA=ON")
endif()

# Threads (dParallel)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(CoreArray PUBLIC Threads::Threads)

# ---------------------------------------------------------------------------
# Cloud access (HTTP / S3 / GCS / Azure) -- vendored from gdscloud.
# Provides read-only opening of GDS files over the network via libcurl.
# Sources live in cloud/ (kept out of the vendored src/ that
# vendor-from-gdsfmt.sh overwrites).
# ---------------------------------------------------------------------------
if(COREARRAY_WITH_CLOUD)
    find_package(CURL REQUIRED)

    target_sources(CoreArray PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/cloud_stream.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/curl_backend.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/http_backend.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/s3_backend.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/gcs_backend.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/azure_backend.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/cloud_open.cpp)
    target_include_directories(CoreArray PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cloud)
    target_link_libraries(CoreArray PRIVATE CURL::libcurl)

    # SHA-256 / HMAC-SHA256 for signing S3 and Azure requests (see
    # cloud/openssl_compat.h): the system CommonCrypto on macOS, BCrypt on
    # Windows, and OpenSSL's libcrypto elsewhere. TLS for https:// is handled
    # inside libcurl, so libssl is never linked here.
    if(APPLE)
        set(COREARRAY_CLOUD_CRYPTO "CommonCrypto")
    elseif(WIN32)
        target_link_libraries(CoreArray PRIVATE bcrypt)
        set(COREARRAY_CLOUD_CRYPTO "BCrypt")
    else()
        find_package(OpenSSL REQUIRED)
        target_link_libraries(CoreArray PRIVATE OpenSSL::Crypto)
        set(COREARRAY_CLOUD_CRYPTO "OpenSSL")
    endif()

    # The cloud core's host-specific strings default to the gdscloud R package
    # (cloud/cloud_stream.h): identify this library in the HTTP User-Agent and
    # point error hints at the C API instead of R functions.
    target_compile_definitions(CoreArray PRIVATE
        "GDSCLOUD_USER_AGENT=\"libCoreArray/${PROJECT_VERSION} (+${PROJECT_HOMEPAGE_URL})\""
        "GDSCLOUD_CONFIG_S3=\"gds_open_cloud()\""
        "GDSCLOUD_CONFIG_GCS=\"gds_open_cloud()\""
        "GDSCLOUD_CONFIG_AZURE=\"gds_open_cloud()\""
        "GDSCLOUD_AZURE_ACCOUNT_FALLBACK=\"\"")

    target_compile_definitions(CoreArray PRIVATE COREARRAY_WITH_CLOUD)
    message(STATUS "CoreArray: cloud access ENABLED (libcurl + ${COREARRAY_CLOUD_CRYPTO})")
else()
    message(STATUS "CoreArray: cloud access disabled")
endif()

# ---------------------------------------------------------------------------
# Genetics: read-only C APIs for the GDS files of SNPRelate (corearray_snp.h)
# and SeqArray (corearray_seq.h), with header-only C++ wrappers (.hpp). Sources
# live in genetics/: common/ is shared, snp/ is the SNP GDS reader, seq/ the
# SeqArray reader, and corearray_genetics.hpp is shared by the C++ wrappers.
# ---------------------------------------------------------------------------
set(COREARRAY_GENETICS_HEADERS "")
if(COREARRAY_WITH_GENETICS)
    target_sources(CoreArray PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/common/selection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/common/gds_util.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/snp/snp_file.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/snp/snp_capi.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/seq/seq_file.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/seq/seq_capi.cpp)
    target_include_directories(CoreArray
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/genetics>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/genetics/snp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/genetics/seq>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/genetics/common)
    list(APPEND COREARRAY_GENETICS_HEADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/snp/corearray_snp.h
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/snp/corearray_snp.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/seq/corearray_seq.h
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/seq/corearray_seq.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/genetics/corearray_genetics.hpp)
    message(STATUS "CoreArray: genetics (SNP GDS, SeqArray) ENABLED")
else()
    message(STATUS "CoreArray: genetics (SNP GDS, SeqArray) disabled")
endif()

# ---------------------------------------------------------------------------
# Install: library, headers, pkg-config, CMake package config
# ---------------------------------------------------------------------------
install(TARGETS CoreArray
    EXPORT CoreArrayTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/CoreArray
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h")

# The stable C API headers, and the header-only C++ wrappers of the genetics
# APIs.
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/capi/corearray.h
    ${COREARRAY_GENETICS_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# pkg-config (-> corearray.pc). A static library also needs its private
# dependencies: the C++ runtime (for C programs), threads, and libcurl plus the
# crypto library when cloud access is built.
get_target_property(COREARRAY_LIBRARY_TYPE CoreArray TYPE)
set(COREARRAY_PC_REQUIRES_PRIVATE "")
set(COREARRAY_PC_LIBS_PRIVATE "")
if(COREARRAY_LIBRARY_TYPE STREQUAL "STATIC_LIBRARY")
    set(cxx_runtime ${CMAKE_CXX_IMPLICIT_LINK_LIBRARIES})
    if(CMAKE_C_IMPLICIT_LINK_LIBRARIES)
        list(REMOVE_ITEM cxx_runtime ${CMAKE_C_IMPLICIT_LINK_LIBRARIES})
    endif()
    foreach(lib IN LISTS cxx_runtime CMAKE_THREAD_LIBS_INIT)
        if(lib MATCHES "^-" OR IS_ABSOLUTE "${lib}")
            string(APPEND COREARRAY_PC_LIBS_PRIVATE " ${lib}")
        else()
            string(APPEND COREARRAY_PC_LIBS_PRIVATE " -l${lib}")
        endif()
    endforeach()
    if(COREARRAY_WITH_CLOUD)
        set(COREARRAY_PC_REQUIRES_PRIVATE "libcurl")
        if(COREARRAY_CLOUD_CRYPTO STREQUAL "OpenSSL")
            string(APPEND COREARRAY_PC_REQUIRES_PRIVATE " libcrypto")
        elseif(COREARRAY_CLOUD_CRYPTO STREQUAL "BCrypt")
            string(APPEND COREARRAY_PC_LIBS_PRIVATE " -lbcrypt")
        endif()
    endif()
    string(STRIP "${COREARRAY_PC_LIBS_PRIVATE}" COREARRAY_PC_LIBS_PRIVATE)
endif()
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/corearray.pc.in
    ${CMAKE_CURRENT_BINARY_DIR}/corearray.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/corearray.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

# CMake package config (-> find_package(CoreArray))
include(CMakePackageConfigHelpers)
set(COREARRAY_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/CoreArray)

install(EXPORT CoreArrayTargets
    FILE CoreArrayTargets.cmake
    NAMESPACE CoreArray::
    DESTINATION ${COREARRAY_CMAKE_DIR})

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CoreArrayConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/CoreArrayConfig.cmake
    INSTALL_DESTINATION ${COREARRAY_CMAKE_DIR})

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/CoreArrayConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/CoreArrayConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/CoreArrayConfigVersion.cmake
    DESTINATION ${COREARRAY_CMAKE_DIR})

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(COREARRAY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
