cmake_minimum_required(VERSION 3.15)
set(PROJECT_NAME "sr_vulkan_flutter")
project(${PROJECT_NAME} LANGUAGES CXX)

option(SR_VULKAN_BUILD_FROM_SOURCE "Build sr_vulkan_c from repository C++ source" OFF)
set(SR_VULKAN_PREBUILT_SO "" CACHE FILEPATH "Optional path to prebuilt libsr_vulkan_c.so")
set(SR_CODEC_PROFILE STANDARD CACHE STRING "Native codec profile (STANDARD or FULL)")
string(TOLOWER "${SR_CODEC_PROFILE}" _sr_profile)
if(_sr_profile STREQUAL "mobile")
    set(_sr_profile standard)
endif()
if(NOT _sr_profile MATCHES "^(standard|full)$")
    message(FATAL_ERROR "Select one SR_CODEC_PROFILE for Flutter: STANDARD or FULL")
endif()
set(_sr_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(_sr_arch STREQUAL "arm64")
    set(_sr_arch aarch64)
endif()

set(_SR_SO_CANDIDATES
    "${SR_VULKAN_PREBUILT_SO}"
    "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt/libsr_vulkan_c.so"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../build_capi_linux_${_sr_arch}/${_sr_profile}/libsr_vulkan_c.so"
)

set(_SR_FOUND_SO "")
foreach(_cand IN LISTS _SR_SO_CANDIDATES)
    if(_cand AND EXISTS "${_cand}")
        set(_SR_FOUND_SO "${_cand}")
        break()
    endif()
endforeach()

set(_sr_heif "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt/libheif.so.1")
set(_sr_de265 "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt/libde265.so.0")
set(_sr_plugins "")
if(EXISTS "${_sr_heif}" AND EXISTS "${_sr_de265}")
    list(APPEND _sr_plugins "${_sr_heif}" "${_sr_de265}")
elseif(EXISTS "${_sr_heif}" OR EXISTS "${_sr_de265}")
    message(FATAL_ERROR "Place both libheif.so.1 and libde265.so.0 in linux/prebuilt/ for HEIF support")
endif()

if(SR_VULKAN_BUILD_FROM_SOURCE OR NOT _SR_FOUND_SO)
    set(SR_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
    set(SR_BUILD_CAPI ON CACHE BOOL "" FORCE)
    set(SR_CAPI_SHARED ON CACHE BOOL "" FORCE)
    set(SR_BUILD_CAPI_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../src" "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkan_src/${_sr_profile}")
    set(sr_vulkan_flutter_bundled_libraries
        $<TARGET_FILE:sr_capi>
        ${_sr_plugins}
        PARENT_SCOPE
    )
else()
    message(STATUS "sr_vulkan_flutter (Linux): bundling prebuilt ${_SR_FOUND_SO}")
    set(sr_vulkan_flutter_bundled_libraries
        "${_SR_FOUND_SO}"
        ${_sr_plugins}
        PARENT_SCOPE
    )
endif()
