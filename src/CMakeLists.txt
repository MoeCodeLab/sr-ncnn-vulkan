# enable global link time optimization
cmake_minimum_required(VERSION 3.15)
cmake_policy(SET CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
#set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

project(sr-vulkan VERSION 3.3.0 LANGUAGES C CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_C_STANDARD 11)

option(USE_SYSTEM_NCNN "build with system libncnn" OFF)
option(USE_SYSTEM_WEBP "build with system libwebp" OFF)
option(USE_SYSTEM_JXL "build with system libjxl" OFF)
option(USE_STATIC_MOLTENVK "link moltenvk static library" OFF)
option(USE_FIND_PYTHON "Documentation for USE_FIND_PYTHON" ON)
option(SR_USE_LIMITED_API "build with CPython Limited API (cp38-abi3)" ON)

option(SR_BUILD_PYTHON "build Python C extension module (sr_vulkan)" ON)
option(SR_BUILD_CAPI "build standalone C/C++ ABI library (sr_capi)" OFF)
if(IOS)
    option(SR_CAPI_SHARED "build sr_capi as a shared library" OFF)
else()
    option(SR_CAPI_SHARED "build sr_capi as a shared library" ON)
endif()
option(SR_ENABLE_HEIF_PLUGIN "enable runtime dynamic loading of external libheif" ON)
set(SR_CAPI_OUTPUT_NAME "sr_vulkan_c" CACHE STRING "Output library base name for sr_capi target")
option(SR_BUILD_CAPI_TESTS "build pure C and C++ tests for sr_capi" OFF)

if(NOT SR_BUILD_PYTHON AND NOT SR_BUILD_CAPI)
    message(FATAL_ERROR "At least one of SR_BUILD_PYTHON or SR_BUILD_CAPI must be ON.")
endif()

if(SR_BUILD_PYTHON)
    if(USE_FIND_PYTHON)
        find_package(Python3 COMPONENTS Interpreter Development)
        set(Python3_USE_STATIC_LIBS FALSE)
    elseif(NOT Python3_INCLUDE_DIRS)
        message(FATAL_ERROR "USE_FIND_PYTHON=OFF with SR_BUILD_PYTHON=ON requires -DPython3_INCLUDE_DIRS=<path to Python headers>.")
    endif()
endif()

if(NOT WIN32 AND NOT ANDROID)
    set(CMAKE_THREAD_LIBS_INIT "-lpthread")
endif()

if(NOT ANDROID)
    set(CMAKE_HAVE_THREADS_LIBRARY 1)
    set(CMAKE_USE_WIN32_THREADS_INIT 0)
    set(CMAKE_USE_PTHREADS_INIT 1)
endif()
set(THREADS_PREFER_PTHREAD_FLAG ON)

find_package(Threads)
if(NOT ANDROID AND NOT IOS)
    find_package(OpenMP)
endif()

if(OPENMP_FOUND)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${OpenMP_C_FLAGS}")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${OpenMP_CXX_FLAGS}")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${OpenMP_EXE_LINKER_FLAGS}")
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include_directories(${CMAKE_CURRENT_BINARY_DIR})

if(ANDROID OR IOS)
    option(SR_ENABLE_IPO "enable link time optimization" OFF)
else()
    option(SR_ENABLE_IPO "enable link time optimization" ON)
endif()

if(SR_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_supported OUTPUT ipo_supported_output)
    if(ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
    else()
        message(WARNING "IPO is not supported: ${ipo_supported_output}")
    endif()
endif()

add_custom_target(generate-spirv DEPENDS ${SHADER_SPV_HEX_FILES})

if(MINGW)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -municode")
endif()

# ---------------------------------------------------------------------------
# 1. Core static library (pure C/C++, zero Python dependency)
# ---------------------------------------------------------------------------
add_library(sr_core STATIC
    spng.c
    exoquant.c
    sr_main.cpp
    sr_model.cpp
    sr_model_diag.cpp
    sr_codec.cpp
    sr_probe.cpp
    sr_anim.cpp
    sr_pipeline.cpp
    sr_heif.cpp
    waifu2x.cpp
    realcugan.cpp
    realsr.cpp
    realesrgan.cpp
)
add_dependencies(sr_core generate-spirv)
set_target_properties(sr_core PROPERTIES
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
target_include_directories(sr_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
)
target_compile_definitions(sr_core
    PRIVATE
        SPNG_STATIC
    PUBLIC
        SR_CORE_VERSION="${PROJECT_VERSION}"
)
if(SR_ENABLE_HEIF_PLUGIN)
    target_compile_definitions(sr_core PUBLIC SR_ENABLE_HEIF_PLUGIN=1)
endif()

set(SR_CODEC_TARGET sr_core)
include(${CMAKE_CURRENT_SOURCE_DIR}/deps_ncnn.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/deps_codec.cmake)

set(SR_CORE_LINK_LIBRARIES ncnn ${DEPS_CODEC_LIBRARIES})

if(WIN32)
    if((USE_SYSTEM_NCNN OR NOT NCNN_SIMPLEVK) AND Vulkan_LIBRARY)
        list(APPEND SR_CORE_LINK_LIBRARIES ${Vulkan_LIBRARY})
    endif()
elseif(APPLE)
    if((USE_STATIC_MOLTENVK OR USE_SYSTEM_NCNN OR NOT NCNN_SIMPLEVK) AND Vulkan_LIBRARY)
        list(APPEND SR_CORE_LINK_LIBRARIES ${Vulkan_LIBRARY})
    endif()
elseif(ANDROID)
    if(TARGET Threads::Threads)
        list(APPEND SR_CORE_LINK_LIBRARIES Threads::Threads)
    endif()
    if(CMAKE_DL_LIBS)
        list(APPEND SR_CORE_LINK_LIBRARIES ${CMAKE_DL_LIBS})
    endif()
    list(APPEND SR_CORE_LINK_LIBRARIES log android m)
    if((USE_SYSTEM_NCNN OR NOT NCNN_SIMPLEVK) AND Vulkan_LIBRARY)
        list(APPEND SR_CORE_LINK_LIBRARIES ${Vulkan_LIBRARY})
    endif()
else()
    if(TARGET Threads::Threads)
        list(APPEND SR_CORE_LINK_LIBRARIES Threads::Threads)
    endif()
    if(CMAKE_DL_LIBS)
        list(APPEND SR_CORE_LINK_LIBRARIES ${CMAKE_DL_LIBS})
    endif()
    list(APPEND SR_CORE_LINK_LIBRARIES m)
    if((USE_SYSTEM_NCNN OR NOT NCNN_SIMPLEVK) AND Vulkan_LIBRARY)
        list(APPEND SR_CORE_LINK_LIBRARIES ${Vulkan_LIBRARY})
    endif()
endif()

if(USE_STATIC_MOLTENVK)
    find_library(CoreFoundation NAMES CoreFoundation)
    find_library(Foundation NAMES Foundation)
    find_library(Metal NAMES Metal)
    find_library(QuartzCore NAMES QuartzCore)
    find_library(CoreGraphics NAMES CoreGraphics)
    find_library(IOSurface NAMES IOSurface)

    if(IOS)
        find_library(UIKit NAMES UIKit)
        list(APPEND SR_CORE_LINK_LIBRARIES
            ${Metal}
            ${QuartzCore}
            ${CoreGraphics}
            ${UIKit}
            ${IOSurface}
            ${Foundation}
            ${CoreFoundation}
        )
    else()
        find_library(Cocoa NAMES Cocoa)
        find_library(IOKit NAMES IOKit)
        list(APPEND SR_CORE_LINK_LIBRARIES
            ${Metal}
            ${QuartzCore}
            ${CoreGraphics}
            ${Cocoa}
            ${IOKit}
            ${IOSurface}
            ${Foundation}
            ${CoreFoundation}
        )
    endif()
endif()

if(NOT MSVC AND TARGET ncnn)
    # ncnn sets -fno-exceptions as PUBLIC when NCNN_DISABLE_EXCEPTION=ON,
    # while sr-vulkan uses C++ try/catch in pipeline and codec error paths.
    # Strip -fno-exceptions from ncnn's INTERFACE_COMPILE_OPTIONS so ncnn stays
    # exception-free without disabling exceptions in sr-vulkan sources.
    get_target_property(_sr_ncnn_iface_opts ncnn INTERFACE_COMPILE_OPTIONS)
    if(_sr_ncnn_iface_opts)
        list(REMOVE_ITEM _sr_ncnn_iface_opts "-fno-exceptions")
        set_target_properties(ncnn PROPERTIES INTERFACE_COMPILE_OPTIONS "${_sr_ncnn_iface_opts}")
    endif()
endif()

target_link_libraries(sr_core PUBLIC ${SR_CORE_LINK_LIBRARIES})
if(NCNN_VULKAN)
    target_compile_definitions(sr_core PUBLIC SR_BUILT_WITH_VULKAN=1)
endif()

# ---------------------------------------------------------------------------
# 2. Python C extension target (sr-vulkan -> sr_vulkan.pyd / sr_vulkan.so)
# ---------------------------------------------------------------------------
if(SR_BUILD_PYTHON)
    add_library(sr-vulkan SHARED sr_py.cpp)
    set_target_properties(sr-vulkan PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        OUTPUT_NAME "sr_vulkan"
        PREFIX ""
    )
    target_include_directories(sr-vulkan PRIVATE ${Python3_INCLUDE_DIRS})
    if(SR_USE_LIMITED_API)
        target_compile_definitions(sr-vulkan PRIVATE SR_USE_LIMITED_API=1 Py_LIMITED_API=0x03080000)
    endif()
    message(STATUS "Python3 include: ${Python3_INCLUDE_DIRS}")

    set(SR_PY_LINK_LIBRARIES sr_core)
    if(WIN32)
        target_link_directories(sr-vulkan PRIVATE ${Python3_LIBRARY_DIRS})
        if(USE_FIND_PYTHON AND NOT PYTHON_LIBRARY)
            if(SR_USE_LIMITED_API)
                find_library(SR_PYTHON3_STABLE_LIB NAMES python3 HINTS ${Python3_LIBRARY_DIRS} NO_DEFAULT_PATH)
                if(SR_PYTHON3_STABLE_LIB)
                    set(SR_PYTHON_LIBRARIES ${SR_PYTHON3_STABLE_LIB})
                else()
                    set(SR_PYTHON_LIBRARIES ${Python3_LIBRARIES})
                endif()
            else()
                set(SR_PYTHON_LIBRARIES ${Python3_LIBRARIES})
            endif()
        else()
            set(SR_PYTHON_LIBRARIES ${PYTHON_LIBRARY})
        endif()
        list(APPEND SR_PY_LINK_LIBRARIES ${SR_PYTHON_LIBRARIES})
        set_target_properties(sr-vulkan PROPERTIES SUFFIX ".pyd")
    elseif(APPLE)
        target_link_options(sr-vulkan PRIVATE -Wl,-undefined,dynamic_lookup)
        set_target_properties(sr-vulkan PROPERTIES SUFFIX ".so")
    elseif(ANDROID)
        if(USE_FIND_PYTHON AND NOT PYTHON_LIBRARY AND Python3_LIBRARIES)
            list(APPEND SR_PY_LINK_LIBRARIES ${Python3_LIBRARIES})
        elseif(PYTHON_LIBRARY)
            list(APPEND SR_PY_LINK_LIBRARIES ${PYTHON_LIBRARY})
        else()
            message(WARNING "ANDROID build without PYTHON_LIBRARY: allowing unresolved Python C-API symbols at link time. For PySide6/python-for-android, passing -DPYTHON_LIBRARY=/path/to/libpython3.x.so is strongly recommended.")
            target_link_options(sr-vulkan PRIVATE -Wl,--unresolved-symbols=ignore-all)
        endif()
        # Android 15+ / Google Play 16 KB ELF page alignment requirement
        target_link_options(sr-vulkan PRIVATE -Wl,-z,max-page-size=16384)
    endif()

    target_link_libraries(sr-vulkan PRIVATE ${SR_PY_LINK_LIBRARIES})
    install(TARGETS sr-vulkan RUNTIME DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

# ---------------------------------------------------------------------------
# 3. Standalone C / C++ ABI target (sr_capi -> sr_vulkan::capi)
# ---------------------------------------------------------------------------
if(SR_BUILD_CAPI)
    if(SR_CAPI_SHARED)
        add_library(sr_capi SHARED sr_capi.cpp)
        target_compile_definitions(sr_capi PRIVATE SR_CAPI_EXPORTS=1)
        if(ANDROID)
            target_link_options(sr_capi PRIVATE -Wl,-z,max-page-size=16384)
        elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SR_ENABLE_HEIF_PLUGIN)
            set_target_properties(sr_capi PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
        elseif(APPLE AND NOT IOS)
            set_target_properties(sr_capi PROPERTIES
                MACOSX_RPATH ON
                INSTALL_NAME_DIR "@rpath"
            )
        endif()
        target_link_libraries(sr_capi PRIVATE sr_core)
    else()
        add_library(sr_capi STATIC sr_capi.cpp)
        target_compile_definitions(sr_capi PUBLIC SR_CAPI_STATIC=1)
        if(IOS)
            target_compile_definitions(sr_capi PRIVATE SR_CAPI_EXPORTS=1)
        endif()
        target_link_libraries(sr_capi PUBLIC sr_core)
    endif()

    add_library(sr_vulkan::capi ALIAS sr_capi)

    set_target_properties(sr_capi PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        OUTPUT_NAME "${SR_CAPI_OUTPUT_NAME}"
        EXPORT_NAME capi
    )
    target_include_directories(sr_capi PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )

    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/package_capi.cmake.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/package_capi.cmake" @ONLY)
    set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME sr_sdk)
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/../include/sr_vulkan_c.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/../include/sr_vulkan_models.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/../include/sr_vulkan.hpp"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE"
        "${CMAKE_CURRENT_SOURCE_DIR}/../THIRD_PARTY_NOTICES.md"
        DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    )

    if(SR_CAPI_SHARED)
        install(TARGETS sr_capi
            EXPORT sr_vulkanTargets
            RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
            LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        )
        install(EXPORT sr_vulkanTargets
            FILE sr_vulkanTargets.cmake
            NAMESPACE sr_vulkan::
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/sr_vulkan"
        )
        configure_package_config_file(
            "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/sr_vulkanConfig.cmake.in"
            "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkanConfig.cmake"
            INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/sr_vulkan"
        )
        write_basic_package_version_file(
            "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkanConfigVersion.cmake"
            VERSION ${PROJECT_VERSION}
            COMPATIBILITY SameMajorVersion
        )
        install(FILES
            "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkanConfig.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/sr_vulkanConfigVersion.cmake"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/sr_vulkan"
        )
    else()
        install(TARGETS sr_capi
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        )
        # Static archives retain their link dependencies. Apple builds merge
        # the slices before packaging. Other desktop SDKs ship the archives.
        if(NOT APPLE)
            foreach(_dep IN ITEMS sr_core ncnn SPIRV glslang)
                if(TARGET ${_dep})
                    install(FILES "$<TARGET_FILE:${_dep}>" DESTINATION "${CMAKE_INSTALL_LIBDIR}")
                endif()
            endforeach()
            install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib/"
                    DESTINATION "${CMAKE_INSTALL_LIBDIR}" OPTIONAL
                    FILES_MATCHING PATTERN "*.a" PATTERN "*.lib")
        endif()
    endif()

    # -----------------------------------------------------------------------
    # 4. Standalone C and C++ native tests (CTest)
    # -----------------------------------------------------------------------
    if(SR_BUILD_CAPI_TESTS)
        enable_testing()

        add_executable(sr_test_capi "${CMAKE_CURRENT_SOURCE_DIR}/../test/capi/test_capi.c")
        target_link_libraries(sr_test_capi PRIVATE sr_vulkan::capi)
        target_compile_definitions(sr_test_capi PRIVATE
            SR_EXPECT_JXL=$<BOOL:${SR_ENABLE_CODEC_JXL}>
            SR_EXPECT_AVIF=$<BOOL:${SR_ENABLE_CODEC_AVIF}>
            SR_EXPECT_AVIF_ENCODE=$<BOOL:${SR_ENABLE_AVIF_ENCODE}>
            SR_EXPECT_TIFF=$<BOOL:${SR_ENABLE_CODEC_TIFF}>
            SR_EXPECT_OPENJPEG=$<BOOL:${SR_ENABLE_CODEC_OPENJPEG}>)
        set_target_properties(sr_test_capi PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

        add_executable(sr_test_cpp_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../test/capi/test_cpp_sdk.cpp")
        target_link_libraries(sr_test_cpp_sdk PRIVATE sr_vulkan::capi)
        set_target_properties(sr_test_cpp_sdk PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON)

        if(WIN32 AND SR_CAPI_SHARED)
            add_custom_command(TARGET sr_test_capi POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:sr_capi>
                    $<TARGET_FILE_DIR:sr_test_capi>
            )
            add_custom_command(TARGET sr_test_cpp_sdk POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:sr_capi>
                    $<TARGET_FILE_DIR:sr_test_cpp_sdk>
            )
        endif()

        set(_SR_TEST_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../test")
        set(_SR_TEST_MODELS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../models")

        add_test(NAME capi_smoke COMMAND sr_test_capi "${_SR_TEST_DATA_DIR}" "${_SR_TEST_MODELS_DIR}")
        add_test(NAME cpp_sdk_smoke COMMAND sr_test_cpp_sdk "${_SR_TEST_DATA_DIR}" "${_SR_TEST_MODELS_DIR}")
    endif()
endif()
