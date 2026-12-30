cmake_minimum_required(VERSION 3.15)
set(PROJECT_NAME "sr_vulkan_flutter")
project(${PROJECT_NAME} LANGUAGES CXX)

option(SR_VULKAN_BUILD_FROM_SOURCE "Build sr_vulkan_c from repository C++ source" OFF)
set(SR_VULKAN_PREBUILT_DLL "" CACHE FILEPATH "Optional path to prebuilt sr_vulkan_c.dll")
set(SR_CODEC_PROFILE STANDARD CACHE STRING "Native codec profile (STANDARD or FULL)")
string(TOLOWER "${SR_CODEC_PROFILE}" _sr_profile)
if(_sr_profile STREQUAL "mobile")
    set(_sr_profile standard)
endif()
if(NOT _sr_profile MATCHES "^(standard|full)$")
    message(FATAL_ERROR "Select one SR_CODEC_PROFILE for Flutter: STANDARD or FULL")
endif()

set(_sr_arch x64)
set(_sr_native "${CMAKE_CURRENT_SOURCE_DIR}/../../../build_capi")
set(_sr_prebuilt "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt")
# Visual Studio can report the host CPU in CMAKE_SYSTEM_PROCESSOR when
# cross-compiling. Prefer the actual target so we never bundle an x64 fallback.
if(CMAKE_VS_PLATFORM_NAME STREQUAL "ARM64" OR MSVC_CXX_ARCHITECTURE_ID STREQUAL "ARM64"
   OR (NOT CMAKE_VS_PLATFORM_NAME AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$"))
    set(_sr_arch arm64)
    string(APPEND _sr_native "/arm64")
    string(APPEND _sr_prebuilt "/arm64")
endif()

set(_SR_DLL_CANDIDATES
    "${SR_VULKAN_PREBUILT_DLL}"
    "${_sr_prebuilt}/sr_vulkan_c.dll"
    "${_sr_native}/${_sr_profile}/Release/sr_vulkan_c.dll"
    "${_sr_native}/${_sr_profile}/sr_vulkan_c.dll"
)

set(_SR_FOUND_DLL "")
foreach(_cand IN LISTS _SR_DLL_CANDIDATES)
    if(_cand AND EXISTS "${_cand}")
        set(_SR_FOUND_DLL "${_cand}")
        break()
    endif()
endforeach()

set(_sr_heif "${_sr_prebuilt}/heif.dll")
set(_sr_de265 "${_sr_prebuilt}/libde265.dll")
set(_sr_plugins "")
if(EXISTS "${_sr_heif}" AND EXISTS "${_sr_de265}")
    list(APPEND _sr_plugins "${_sr_heif}" "${_sr_de265}")
elseif(EXISTS "${_sr_heif}" OR EXISTS "${_sr_de265}")
    message(FATAL_ERROR "Place both heif.dll and libde265.dll in ${_sr_prebuilt} for HEIF support")
endif()

if(SR_VULKAN_BUILD_FROM_SOURCE OR NOT _SR_FOUND_DLL)
    set(SR_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
    set(SR_BUILD_CAPI ON CACHE BOOL "" FORCE)
    set(SR_CAPI_SHARED ON CACHE BOOL "" FORCE)
    set(SR_BUILD_CAPI_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../src" "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkan_src/${_sr_arch}/${_sr_profile}")
    set(sr_vulkan_flutter_bundled_libraries
        $<TARGET_FILE:sr_capi>
        ${_sr_plugins}
        PARENT_SCOPE
    )
else()
    message(STATUS "sr_vulkan_flutter (Windows): bundling prebuilt ${_SR_FOUND_DLL}")
    set(sr_vulkan_flutter_bundled_libraries
        "${_SR_FOUND_DLL}"
        ${_sr_plugins}
        PARENT_SCOPE
    )
endif()
