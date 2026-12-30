
if(NOT DEFINED SR_CODEC_TARGET OR "${SR_CODEC_TARGET}" STREQUAL "")
    set(SR_CODEC_TARGET sr_core)
endif()

if(SR_BUILD_PYTHON)
    set(_SR_DEFAULT_PROFILE FULL)
else()
    set(_SR_DEFAULT_PROFILE STANDARD)
endif()
set(SR_CODEC_PROFILE "${_SR_DEFAULT_PROFILE}" CACHE STRING "Codec profile: STANDARD or FULL (MOBILE aliases STANDARD)")
set_property(CACHE SR_CODEC_PROFILE PROPERTY STRINGS STANDARD FULL MOBILE)
string(TOUPPER "${SR_CODEC_PROFILE}" _SR_CODEC_PROFILE_UPPER)
if(_SR_CODEC_PROFILE_UPPER STREQUAL "MOBILE")
    set(_SR_CODEC_PROFILE_UPPER STANDARD)
endif()
if(_SR_CODEC_PROFILE_UPPER STREQUAL "STANDARD")
    set(_SR_OPT_CODEC_DEFAULT OFF)
elseif(_SR_CODEC_PROFILE_UPPER STREQUAL "FULL")
    set(_SR_OPT_CODEC_DEFAULT ON)
else()
    message(FATAL_ERROR "Invalid SR_CODEC_PROFILE='${SR_CODEC_PROFILE}'. Use STANDARD or FULL (one profile per build directory).")
endif()

# Cache only the user's override. AUTO follows the profile even when a host
# project (e.g. Flutter) switches profiles in an existing CMake cache.
function(sr_codec_option var description)
    set(${var} AUTO CACHE STRING "${description} (AUTO follows SR_CODEC_PROFILE)")
    set_property(CACHE ${var} PROPERTY STRINGS AUTO ON OFF)
    if("${${var}}" STREQUAL "AUTO")
        set(${var} ${_SR_OPT_CODEC_DEFAULT} PARENT_SCOPE)
    endif()
endfunction()
sr_codec_option(SR_ENABLE_CODEC_JXL "enable JPEG XL codec")
sr_codec_option(SR_ENABLE_CODEC_AVIF "enable AVIF codec via libavif + libaom")
sr_codec_option(SR_ENABLE_CODEC_TIFF "enable TIFF codec via libtiff")
sr_codec_option(SR_ENABLE_CODEC_OPENJPEG "enable JPEG 2000 (JP2/J2K) codec via openjpeg")
sr_codec_option(SR_ENABLE_AVIF_ENCODE "enable AVIF encoding via libaom encoder")

option(USE_SYSTEM_JPEG "build with system libjpeg" OFF)
option(USE_SYSTEM_ZLIB "build with system zlib" OFF)
option(USE_SYSTEM_PNG "build with system libpng" OFF)
option(USE_SYSTEM_WEBP "build with system libwebp" OFF)
option(USE_SYSTEM_AVIF "build with system libavif" OFF)
option(USE_SYSTEM_TIFF "build with system libtiff" OFF)
option(USE_SYSTEM_OPENJPEG "build with system openjpeg" OFF)

if(NOT SR_ENABLE_CODEC_AVIF)
    set(SR_ENABLE_AVIF_ENCODE OFF)
endif()

set(JXL_LIBRARIES)
set(AVIF_LIBRARIES)
set(TIFF_LIBRARIES)
set(OPENJPEG_LIBRARIES)
set(WebP_LIBRARIES)
set(JPEG_LIBRARIES)
set(PNG_LIBRARIES)
set(ZLIB_LIBRARIES)

if(USE_SYSTEM_JPEG)
    find_package(JPEG)
    if(NOT TARGET JPEG::JPEG)
        message(WARNING "jpeg target not found! USE_SYSTEM_JPEG will be turned off.")
        set(USE_SYSTEM_JPEG OFF)
    endif()
endif()

if(USE_SYSTEM_ZLIB)
    find_package(ZLIB)
    if(NOT TARGET ZLIB::ZLIB)
        message(WARNING "zlib target not found! USE_SYSTEM_ZLIB will be turned off.")
        set(USE_SYSTEM_ZLIB OFF)
    endif()
endif()

if(USE_SYSTEM_PNG)
    find_package(PNG)
    if(NOT TARGET PNG::PNG)
        message(WARNING "png target not found! USE_SYSTEM_PNG will be turned off.")
        set(USE_SYSTEM_PNG OFF)
    endif()
endif()

if(USE_SYSTEM_WEBP)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEM_WEBP QUIET libwebp libwebpdemux libwebpmux)
    endif()
    if(SYSTEM_WEBP_FOUND)
        target_include_directories(${SR_CODEC_TARGET} PRIVATE ${SYSTEM_WEBP_INCLUDE_DIRS})
        target_link_directories(${SR_CODEC_TARGET} PUBLIC ${SYSTEM_WEBP_LIBRARY_DIRS})
        set(WebP_LIBRARIES ${SYSTEM_WEBP_LIBRARIES})
    else()
        find_package(WebP QUIET)
        if(TARGET WebP::webp)
            set(WebP_LIBRARIES WebP::webp WebP::webpdemux WebP::libwebpmux)
        elseif(TARGET webp)
            set(WebP_LIBRARIES webp webpdemux webpmux)
        else()
            message(WARNING "webp target not found! USE_SYSTEM_WEBP will be turned off.")
            set(USE_SYSTEM_WEBP OFF)
        endif()
    endif()
endif()

if(SR_ENABLE_CODEC_JXL AND USE_SYSTEM_JXL)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEM_JXL QUIET libjxl libjxl_threads)
    endif()
    if(SYSTEM_JXL_FOUND)
        target_include_directories(${SR_CODEC_TARGET} PUBLIC $<BUILD_INTERFACE:${SYSTEM_JXL_INCLUDE_DIRS}>)
        target_link_directories(${SR_CODEC_TARGET} PUBLIC ${SYSTEM_JXL_LIBRARY_DIRS})
        set(JXL_LIBRARIES ${SYSTEM_JXL_LIBRARIES})
    else()
        message(WARNING "libjxl not found! USE_SYSTEM_JXL will be turned off.")
        set(USE_SYSTEM_JXL OFF)
    endif()
endif()

if(MSVC)
    set(DEPS_PIC_CMAKE_ARGS -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
elseif(ANDROID OR CMAKE_TOOLCHAIN_FILE)
    # Avoid setting CMAKE_C_FLAGS / CMAKE_CXX_FLAGS on the command line when using a
    # toolchain file (such as Android NDK's android.toolchain.cmake), as doing so
    # suppresses the toolchain's CMAKE_C_FLAGS_INIT / CMAKE_CXX_FLAGS_INIT.
    set(DEPS_PIC_CMAKE_ARGS -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
else()
    set(DEPS_PIC_CMAKE_ARGS -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_CXX_FLAGS=-fPIC -DCMAKE_C_FLAGS=-fPIC)
endif()

set(_SR_DEPS_TOOLCHAIN_CMAKE_ARGS)
if(CMAKE_TOOLCHAIN_FILE)
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE})
else()
    if(CMAKE_C_COMPILER)
        list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER})
    endif()
    if(CMAKE_CXX_COMPILER)
        list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})
    endif()
    if(CMAKE_CROSSCOMPILING OR APPLE)
        if(CMAKE_ASM_COMPILER)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_ASM_COMPILER=${CMAKE_ASM_COMPILER})
        endif()
        if(CMAKE_AR)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_AR=${CMAKE_AR})
        endif()
        if(CMAKE_RANLIB)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_RANLIB=${CMAKE_RANLIB})
        endif()
        if(CMAKE_SYSTEM_NAME)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME})
        endif()
        if(CMAKE_SYSTEM_PROCESSOR)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR})
        endif()
        if(CMAKE_SYSROOT)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_SYSROOT=${CMAKE_SYSROOT})
        endif()
        if(CMAKE_C_COMPILER_TARGET)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_C_COMPILER_TARGET=${CMAKE_C_COMPILER_TARGET})
        endif()
        if(CMAKE_CXX_COMPILER_TARGET)
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET})
        endif()
    endif()
endif()
if(CMAKE_MAKE_PROGRAM)
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM})
endif()
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES})
endif()
if(APPLE AND CMAKE_OSX_SYSROOT)
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT})
endif()
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
if(IOS AND DEFINED IPHONEOS_DEPLOYMENT_TARGET AND NOT "${IPHONEOS_DEPLOYMENT_TARGET}" STREQUAL "")
    list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -DIPHONEOS_DEPLOYMENT_TARGET=${IPHONEOS_DEPLOYMENT_TARGET})
endif()
if(IOS AND CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64" AND CMAKE_OSX_DEPLOYMENT_TARGET)
    # NASM does not infer the simulator platform from Clang's target flags.
    # Give the JPEG and AV1 assembly objects an LC_BUILD_VERSION of their own.
    find_program(SR_IOS_NASM nasm NO_CMAKE_FIND_ROOT_PATH)
    if(SR_IOS_NASM)
        execute_process(COMMAND "${SR_IOS_NASM}" -v OUTPUT_VARIABLE _sr_nasm_version)
        if(_sr_nasm_version MATCHES "NASM version ([0-9]+)" AND CMAKE_MATCH_1 GREATER_EQUAL 3)
            string(REPLACE "." "," _sr_ios_min "${CMAKE_OSX_DEPLOYMENT_TARGET}")
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS
                "-DCMAKE_ASM_NASM_COMPILER=${SR_IOS_NASM}"
                "-DCMAKE_ASM_NASM_FLAGS:STRING=--pragma \"macho build_version iossimulator,${_sr_ios_min}\"")
        endif()
    endif()
endif()
if(ANDROID)
    foreach(_sr_android_var IN ITEMS
        ANDROID_ABI
        ANDROID_PLATFORM
        ANDROID_NATIVE_API_LEVEL
        ANDROID_STL
        ANDROID_NDK
        ANDROID_TOOLCHAIN
        ANDROID_ARM_NEON
        ANDROID_USE_LEGACY_TOOLCHAIN_FILE
        CMAKE_ANDROID_ARCH_ABI
        CMAKE_ANDROID_API
        CMAKE_ANDROID_NDK
        CMAKE_ANDROID_STL_TYPE
    )
        if(DEFINED ${_sr_android_var} AND NOT "${${_sr_android_var}}" STREQUAL "")
            list(APPEND _SR_DEPS_TOOLCHAIN_CMAKE_ARGS -D${_sr_android_var}=${${_sr_android_var}})
        endif()
    endforeach()
endif()

if(NOT USE_SYSTEM_JPEG)
    # build libjpeg-turbo library
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libjpeg-turbo/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    ExternalProject_Add(deps-libjpeg-turbo
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libjpeg-turbo"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libjpeg-turbo"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DENABLE_SHARED=OFF
            -DENABLE_STATIC=ON
            -DWITH_TURBOJPEG=OFF
            -DWITH_TOOLS=OFF
            -DWITH_TESTS=OFF
            -DWITH_CRT_DLL=ON
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )
    add_dependencies(${SR_CODEC_TARGET} deps-libjpeg-turbo)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    if(WIN32)
        set(JPEG_LIBRARIES jpeg-static)
    else()
        set(JPEG_LIBRARIES jpeg)
    endif()
endif()

if(NOT USE_SYSTEM_ZLIB)
    # build zlib library
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/zlib-ng/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    ExternalProject_Add(deps-zlib-ng
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/zlib-ng"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/zlib-ng"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -DWITH_GZFILEOP=OFF
            -DZLIB_COMPAT=ON
            -DZLIB_ENABLE_TESTS=OFF
            -DZLIBNG_ENABLE_TESTS=OFF
            -DWITH_GTEST=OFF
            -DWITH_FUZZERS=OFF
            -DWITH_BENCHMARKS=OFF
            -DWITH_OPTIM=ON
            -DWITH_REDUCED_MEM=OFF
            -DWITH_NEW_STRATEGIES=ON
            -DWITH_RUNTIME_CPU_DETECTION=ON
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    add_dependencies(${SR_CODEC_TARGET} deps-zlib-ng)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    if(WIN32)
        set(ZLIB_LIBRARIES zlibstatic)
    else()
        set(ZLIB_LIBRARIES z)
    endif()
endif()

if(NOT USE_SYSTEM_PNG)
    # build libpng library
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libpng/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    set(_SR_PNG_EXTRA_ARGS)
    if(DEFINED PNG_ARM_NEON AND NOT "${PNG_ARM_NEON}" STREQUAL "")
        list(APPEND _SR_PNG_EXTRA_ARGS -DPNG_ARM_NEON=${PNG_ARM_NEON})
    endif()

    if(USE_SYSTEM_ZLIB)
        ExternalProject_Add(deps-libpng
            SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libpng"
            BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libpng"
            INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
            CMAKE_ARGS
                ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
                -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
                -DCMAKE_INSTALL_INCLUDEDIR=include
                -DCMAKE_INSTALL_LIBDIR=lib
                -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
                -DPNG_SHARED=OFF
                -DPNG_STATIC=ON
                -DPNG_TESTS=OFF
                -DPNG_TOOLS=OFF
                -DPNG_HARDWARE_OPTIMIZATIONS=ON
                ${_SR_PNG_EXTRA_ARGS}
                -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
                -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
                ${DEPS_PIC_CMAKE_ARGS}
            BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
            INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        )
    else()
        if(WIN32)
            set(_SR_PNG_ZLIB_LIB "<INSTALL_DIR>/lib/zlibstatic.lib")
        else()
            set(_SR_PNG_ZLIB_LIB "<INSTALL_DIR>/lib/libz.a")
        endif()

        ExternalProject_Add(deps-libpng
            SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libpng"
            BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libpng"
            INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
            CMAKE_ARGS
                ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
                -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
                -DCMAKE_INSTALL_INCLUDEDIR=include
                -DCMAKE_INSTALL_LIBDIR=lib
                -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
                -DPNG_SHARED=OFF
                -DPNG_STATIC=ON
                -DPNG_TESTS=OFF
                -DPNG_TOOLS=OFF
                -DPNG_HARDWARE_OPTIMIZATIONS=ON
                ${_SR_PNG_EXTRA_ARGS}
                -DZLIB_ROOT=<INSTALL_DIR>
                -DZLIB_INCLUDE_DIR=<INSTALL_DIR>/include
                -DZLIB_LIBRARY=${_SR_PNG_ZLIB_LIB}
                -DZLIB_USE_STATIC_LIBS=TRUE
                -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
                -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
                ${DEPS_PIC_CMAKE_ARGS}
            BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
            INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        )

        add_dependencies(deps-libpng deps-zlib-ng)
    endif()

    add_dependencies(${SR_CODEC_TARGET} deps-libpng)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    if(WIN32)
        set(PNG_LIBRARIES libpng16_static)
    else()
        set(PNG_LIBRARIES png)
    endif()
endif()

if(NOT USE_SYSTEM_WEBP)
    # build libwebp library
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libwebp/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    ExternalProject_Add(deps-libwebp
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libwebp"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libwebp"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -DWEBP_ENABLE_SIMD=ON
            -DWEBP_BUILD_ANIM_UTILS=OFF
            -DWEBP_BUILD_CWEBP=OFF
            -DWEBP_BUILD_DWEBP=OFF
            -DWEBP_BUILD_GIF2WEBP=OFF
            -DWEBP_BUILD_IMG2WEBP=OFF
            -DWEBP_BUILD_VWEBP=OFF
            -DWEBP_BUILD_WEBPINFO=OFF
            -DWEBP_BUILD_WEBPMUX=OFF
            -DWEBP_BUILD_EXTRAS=OFF
            -DWEBP_BUILD_WEBP_JS=OFF
            -DWEBP_NEAR_LOSSLESS=OFF
            -DWEBP_ENABLE_SWAP_16BIT_CSP=OFF
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    add_dependencies(${SR_CODEC_TARGET} deps-libwebp)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    if(WIN32)
        set(WebP_LIBRARIES libwebp libwebpdecoder libwebpdemux libwebpmux libsharpyuv)
    elseif(ANDROID)
        set(WebP_LIBRARIES webp webpdecoder webpdemux webpmux sharpyuv cpufeatures-webp)
    else()
        set(WebP_LIBRARIES webp webpdecoder webpdemux webpmux sharpyuv)
    endif()
endif()

if(SR_ENABLE_CODEC_JXL AND NOT USE_SYSTEM_JXL)
    # build libjxl library
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libjxl/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)
    ExternalProject_Add(deps-libjxl
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libjxl"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libjxl"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -DJPEGXL_ENABLE_TRANSCODE_JPEG=OFF 
            -DJPEGXL_ENABLE_TOOLS=OFF
            -DJPEGXL_ENABLE_BENCHMARK=OFF 
            -DJPEGXL_ENABLE_EXAMPLES=OFF 
            -DJPEGXL_ENABLE_MANPAGES=OFF 
            -DJPEGXL_ENABLE_DOXYGEN=OFF 
            -DJPEGXL_ENABLE_JNI=OFF 
            -DJPEGXL_ENABLE_PLUGINS=OFF
            -DJPEGXL_ENABLE_SJPEG=OFF 
            -DJPEGXL_ENABLE_VIEWERS=OFF 
            -DJPEGXL_ENABLE_GIF=OFF
            -DJPEGXL_ENABLE_APNG=OFF
            -DJPEGXL_ENABLE_SKCMS=ON 
            -DBUILD_TESTING=OFF
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    add_dependencies(${SR_CODEC_TARGET} deps-libjxl)

    target_include_directories(${SR_CODEC_TARGET} PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/deps-install/include>")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    target_compile_definitions(${SR_CODEC_TARGET} PUBLIC JXL_STATIC_DEFINE JXL_CMS_STATIC_DEFINE JXL_THREADS_STATIC_DEFINE)
    if(WIN32)
        set(JXL_LIBRARIES jxl jxl_cms jxl_threads hwy brotlienc brotlidec brotlicommon)
    else()
        set(JXL_LIBRARIES jxl jxl_cms jxl_threads hwy brotlienc brotlidec brotlicommon)
    endif()
endif()

if(SR_ENABLE_CODEC_JXL)
    target_compile_definitions(${SR_CODEC_TARGET} PUBLIC SR_ENABLE_CODEC_JXL=1)
else()
    # Use just the portable skcms backend for ICC conversion, without linking
    # the JPEG XL codec, Highway or Brotli. Keep it in sr_core for static SDKs.
    set(_SR_SKCMS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libjxl/third_party/skcms")
    if(NOT EXISTS "${_SR_SKCMS_DIR}/skcms.cc")
        message(FATAL_ERROR "ICC conversion needs skcms. Run git submodule update --init --recursive src/libjxl")
    endif()
    add_library(sr_skcms OBJECT
        "${_SR_SKCMS_DIR}/skcms.cc"
        "${_SR_SKCMS_DIR}/src/skcms_TransformBaseline.cc")
    set_target_properties(sr_skcms PROPERTIES CXX_STANDARD 17 POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
    target_compile_definitions(sr_skcms PRIVATE SKCMS_DISABLE_HSW SKCMS_DISABLE_SKX SKCMS_FORCE_BASELINE)
    target_include_directories(sr_skcms PRIVATE "${_SR_SKCMS_DIR}")
    target_sources(${SR_CODEC_TARGET} PRIVATE $<TARGET_OBJECTS:sr_skcms>)
    target_include_directories(${SR_CODEC_TARGET} PUBLIC "$<BUILD_INTERFACE:${_SR_SKCMS_DIR}>")
endif()

if(SR_ENABLE_CODEC_AVIF AND USE_SYSTEM_AVIF)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEM_AVIF QUIET libavif)
    endif()
    if(SYSTEM_AVIF_FOUND)
        target_include_directories(${SR_CODEC_TARGET} PRIVATE ${SYSTEM_AVIF_INCLUDE_DIRS})
        target_link_directories(${SR_CODEC_TARGET} PUBLIC ${SYSTEM_AVIF_LIBRARY_DIRS})
        set(AVIF_LIBRARIES ${SYSTEM_AVIF_LIBRARIES})
    else()
        find_package(libavif QUIET)
        if(TARGET avif)
            set(AVIF_LIBRARIES avif)
        else()
            message(WARNING "libavif not found! USE_SYSTEM_AVIF will be turned off.")
            set(USE_SYSTEM_AVIF OFF)
        endif()
    endif()
endif()

if(SR_ENABLE_CODEC_AVIF AND NOT USE_SYSTEM_AVIF)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/aom/CMakeLists.txt" OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libavif/CMakeLists.txt")
        message(FATAL_ERROR "The aom/libavif submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    set(_SR_DEPS_INCDIR "include")
    set(_SR_DEPS_LIBDIR "lib")

    find_program(SR_PERL_EXECUTABLE NAMES perl
        HINTS
            "C:/Program Files/Git/usr/bin"
            "C:/Program Files (x86)/Git/usr/bin"
            "C:/Strawberry/perl/bin"
            "C:/Perl64/bin"
        NO_CMAKE_FIND_ROOT_PATH
    )
    if(NOT SR_PERL_EXECUTABLE)
        message(FATAL_ERROR "Perl is required to build libaom. Install Perl or Git for Windows.")
    endif()

    set(_SR_AOM_EXTRA_ARGS -DPERL_EXECUTABLE=${SR_PERL_EXECUTABLE})
    set(_SR_NEED_X86_ASM FALSE)

    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _SR_OSX_ARCH_COUNT)
        if(_SR_OSX_ARCH_COUNT GREATER 1)
            message(FATAL_ERROR "libaom cannot be built as a multi-arch single target (${CMAKE_OSX_ARCHITECTURES}). Build arm64 and x86_64 separately and combine with lipo (see build_python_mac.sh / build_capi_mac.sh).")
        endif()
        if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=arm64)
        elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=x86_64)
            if(IOS)
                # libaom 3.15 maps only Darwin to Mach-O and overrides CMake's
                # NASM object format with ELF for iOS. Preserve the simulator SDK
                # and override just its assembler rule for Ninja/Makefiles.
                list(APPEND _SR_AOM_EXTRA_ARGS
                    "-DCMAKE_ASM_NASM_COMPILE_OBJECT:STRING=<CMAKE_ASM_NASM_COMPILER> <DEFINES> <INCLUDES> <FLAGS> -f macho64 -o <OBJECT> <SOURCE>")
            endif()
            set(_SR_NEED_X86_ASM TRUE)
        endif()
    elseif(ANDROID)
        if(CMAKE_C_COMPILER)
            list(APPEND _SR_AOM_EXTRA_ARGS -DCMAKE_ASM_COMPILER=${CMAKE_C_COMPILER})
        endif()
        if(ANDROID_ABI STREQUAL "arm64-v8a")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=arm64)
        elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=armv7)
        elseif(ANDROID_ABI STREQUAL "x86_64")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=x86_64)
            set(_SR_NEED_X86_ASM TRUE)
        elseif(ANDROID_ABI STREQUAL "x86")
            list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=x86)
            set(_SR_NEED_X86_ASM TRUE)
        endif()
    elseif(MSVC AND (CMAKE_VS_PLATFORM_NAME STREQUAL "ARM64" OR MSVC_CXX_ARCHITECTURE_ID STREQUAL "ARM64"))
        # VS -A ARM64 can still report the x64 host as CMAKE_SYSTEM_PROCESSOR.
        list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=arm64)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$" AND NOT (MSVC AND CMAKE_VS_PLATFORM_NAME STREQUAL "x64"))
        list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=arm64)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^armv7")
        list(APPEND _SR_AOM_EXTRA_ARGS -DAOM_TARGET_CPU=armv7)
    elseif(WIN32 OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86)$")
        set(_SR_NEED_X86_ASM TRUE)
    endif()

    if(_SR_NEED_X86_ASM)
        find_program(SR_NASM_EXECUTABLE NAMES nasm
            HINTS "C:/NASM" "C:/Program Files/NASM" "/opt/homebrew/bin" "/usr/local/bin"
            NO_CMAKE_FIND_ROOT_PATH
        )
        if(SR_NASM_EXECUTABLE)
            list(APPEND _SR_AOM_EXTRA_ARGS -DENABLE_NASM=ON -DCMAKE_ASM_NASM_COMPILER=${SR_NASM_EXECUTABLE})
        else()
            find_program(SR_YASM_EXECUTABLE NAMES yasm
                HINTS "/opt/homebrew/bin" "/usr/local/bin"
                NO_CMAKE_FIND_ROOT_PATH
            )
            if(SR_YASM_EXECUTABLE)
                list(APPEND _SR_AOM_EXTRA_ARGS -DCMAKE_ASM_NASM_COMPILER=${SR_YASM_EXECUTABLE})
            else()
                message(FATAL_ERROR "nasm or yasm is required to build libaom on x86/x86_64. Please install nasm.")
            endif()
        endif()
    endif()

    if(SR_ENABLE_AVIF_ENCODE)
        set(_SR_AOM_ENABLE_ENCODER 1)
        set(_SR_AVIF_ENABLE_ENCODE ON)
        set(_SR_AVIF_SHARPYUV SYSTEM)
    else()
        set(_SR_AOM_ENABLE_ENCODER 0)
        set(_SR_AVIF_ENABLE_ENCODE OFF)
        set(_SR_AVIF_SHARPYUV OFF)
    endif()

    ExternalProject_Add(deps-aom
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/aom"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/aom"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=${_SR_DEPS_INCDIR}
            -DCMAKE_INSTALL_LIBDIR=${_SR_DEPS_LIBDIR}
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            # aomdec/aomenc are separate applications. Their install rules
            # require bundle destinations on iOS. We only link libaom.
            -DENABLE_APPS=0
            -DENABLE_DOCS=0
            -DENABLE_EXAMPLES=0
            -DENABLE_TESTS=0
            -DENABLE_TESTDATA=0
            -DENABLE_TOOLS=0
            -DCONFIG_AV1_DECODER=1
            -DCONFIG_AV1_ENCODER=${_SR_AOM_ENABLE_ENCODER}
            -DCONFIG_AV1_HIGHBITDEPTH=1
            -DCONFIG_ACCOUNTING=0
            -DCONFIG_INSPECTION=0
            -DCONFIG_MULTITHREAD=1
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${_SR_AOM_EXTRA_ARGS}
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    if(WIN32)
        set(_SR_AOM_STATIC_LIB "<INSTALL_DIR>/${_SR_DEPS_LIBDIR}/aom.lib")
        set(_SR_SHARPYUV_STATIC_LIB "<INSTALL_DIR>/${_SR_DEPS_LIBDIR}/libsharpyuv.lib")
    else()
        set(_SR_AOM_STATIC_LIB "<INSTALL_DIR>/${_SR_DEPS_LIBDIR}/libaom.a")
        set(_SR_SHARPYUV_STATIC_LIB "<INSTALL_DIR>/${_SR_DEPS_LIBDIR}/libsharpyuv.a")
    endif()

    set(_SR_AVIF_SHARPYUV_ARGS -DAVIF_LIBSHARPYUV=${_SR_AVIF_SHARPYUV})
    if(SR_ENABLE_AVIF_ENCODE AND NOT USE_SYSTEM_WEBP)
        list(APPEND _SR_AVIF_SHARPYUV_ARGS
            -DLIBSHARPYUV_INCLUDE_DIR=<INSTALL_DIR>/${_SR_DEPS_INCDIR}/webp
            -DLIBSHARPYUV_LIBRARY=${_SR_SHARPYUV_STATIC_LIB}
        )
    endif()

    ExternalProject_Add(deps-libavif
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libavif"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libavif"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=${_SR_DEPS_INCDIR}
            -DCMAKE_INSTALL_LIBDIR=${_SR_DEPS_LIBDIR}
            -DCMAKE_PREFIX_PATH=<INSTALL_DIR>
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -DAVIF_CODEC_AOM=SYSTEM
            -DAVIF_CODEC_AOM_DECODE=ON
            -DAVIF_CODEC_AOM_ENCODE=${_SR_AVIF_ENABLE_ENCODE}
            -DAOM_INCLUDE_DIR=<INSTALL_DIR>/${_SR_DEPS_INCDIR}
            -DAOM_LIBRARY=${_SR_AOM_STATIC_LIB}
            -DAVIF_LIBYUV=OFF
            ${_SR_AVIF_SHARPYUV_ARGS}
            -DAVIF_BUILD_APPS=OFF
            -DAVIF_BUILD_TESTS=OFF
            -DAVIF_BUILD_EXAMPLES=OFF
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    add_dependencies(deps-libavif deps-aom)
    if(SR_ENABLE_AVIF_ENCODE AND NOT USE_SYSTEM_WEBP)
        add_dependencies(deps-libavif deps-libwebp)
    endif()
    add_dependencies(${SR_CODEC_TARGET} deps-libavif)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/${_SR_DEPS_INCDIR}")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/${_SR_DEPS_LIBDIR}")
    # Order matters on GNU ld: avif must appear before aom
    set(AVIF_LIBRARIES avif aom)
endif()

if(SR_ENABLE_CODEC_AVIF)
    target_compile_definitions(${SR_CODEC_TARGET} PUBLIC SR_ENABLE_CODEC_AVIF=1 SR_ENABLE_AVIF=1)
    if(SR_ENABLE_AVIF_ENCODE)
        target_compile_definitions(${SR_CODEC_TARGET} PUBLIC SR_ENABLE_AVIF_ENCODE=1)
    endif()
endif()

if(SR_ENABLE_CODEC_TIFF AND USE_SYSTEM_TIFF)
    find_package(TIFF QUIET)
    if(TIFF_FOUND)
        if(TARGET TIFF::TIFF)
            set(TIFF_LIBRARIES TIFF::TIFF)
        endif()
    else()
        message(WARNING "libtiff not found! USE_SYSTEM_TIFF will be turned off.")
        set(USE_SYSTEM_TIFF OFF)
    endif()
endif()

if(SR_ENABLE_CODEC_TIFF AND NOT USE_SYSTEM_TIFF)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libtiff/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    set(_SR_TIFF_EXTRA_ARGS)
    if(NOT USE_SYSTEM_ZLIB)
        if(WIN32)
            set(_SR_TIFF_ZLIB_LIB "<INSTALL_DIR>/lib/zlibstatic.lib")
        else()
            set(_SR_TIFF_ZLIB_LIB "<INSTALL_DIR>/lib/libz.a")
        endif()
        list(APPEND _SR_TIFF_EXTRA_ARGS
            -DZLIB_ROOT=<INSTALL_DIR>
            -DZLIB_INCLUDE_DIR=<INSTALL_DIR>/include
            -DZLIB_LIBRARY=${_SR_TIFF_ZLIB_LIB}
            -DZLIB_USE_STATIC_LIBS=TRUE
        )
    endif()
    if(NOT USE_SYSTEM_JPEG)
        if(WIN32)
            set(_SR_TIFF_JPEG_LIB "<INSTALL_DIR>/lib/jpeg-static.lib")
        else()
            set(_SR_TIFF_JPEG_LIB "<INSTALL_DIR>/lib/libjpeg.a")
        endif()
        list(APPEND _SR_TIFF_EXTRA_ARGS
            -DJPEG_INCLUDE_DIR=<INSTALL_DIR>/include
            -DJPEG_LIBRARY=${_SR_TIFF_JPEG_LIB}
        )
    endif()

    ExternalProject_Add(deps-libtiff
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libtiff"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libtiff"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_PREFIX_PATH=<INSTALL_DIR>
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -Dtiff-static=ON
            # The iOS SDK bundles the archive itself, not a nested framework.
            -Dtiff-framework=OFF
            -Dtiff-tools=OFF
            -Dtiff-tests=OFF
            -Dtiff-contrib=OFF
            -Dtiff-docs=OFF
            -Dtiff-cxx=OFF
            -Dtiff-opengl=OFF
            -Dzlib=ON
            -Dlibdeflate=OFF
            -Djpeg=ON
            -Dold-jpeg=OFF
            -Djpeg12=OFF
            -Djbig=OFF
            -Dlerc=OFF
            -Dlzma=OFF
            -Dzstd=OFF
            -Dwebp=OFF
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${_SR_TIFF_EXTRA_ARGS}
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    if(NOT USE_SYSTEM_ZLIB)
        add_dependencies(deps-libtiff deps-zlib-ng)
    endif()
    if(NOT USE_SYSTEM_JPEG)
        add_dependencies(deps-libtiff deps-libjpeg-turbo)
    endif()
    add_dependencies(${SR_CODEC_TARGET} deps-libtiff)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    set(TIFF_LIBRARIES tiff)
endif()

if(SR_ENABLE_CODEC_TIFF)
    target_compile_definitions(${SR_CODEC_TARGET} PUBLIC SR_ENABLE_CODEC_TIFF=1)
endif()

if(SR_ENABLE_CODEC_OPENJPEG AND USE_SYSTEM_OPENJPEG)
    find_package(OpenJPEG QUIET)
    if(OpenJPEG_FOUND)
        target_include_directories(${SR_CODEC_TARGET} PRIVATE ${OPENJPEG_INCLUDE_DIRS})
        set(OPENJPEG_LIBRARIES openjp2)
    else()
        message(WARNING "openjpeg not found! USE_SYSTEM_OPENJPEG will be turned off.")
        set(USE_SYSTEM_OPENJPEG OFF)
    endif()
endif()

if(SR_ENABLE_CODEC_OPENJPEG AND NOT USE_SYSTEM_OPENJPEG)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/openjpeg/CMakeLists.txt")
        message(FATAL_ERROR "The submodules were not downloaded! Please update submodules with \"git submodule update --init --recursive\" and try again.")
    endif()

    include(ExternalProject)

    ExternalProject_Add(deps-openjpeg
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/openjpeg"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/openjpeg"
        INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/deps-install"
        CMAKE_ARGS
            ${_SR_DEPS_TOOLCHAIN_CMAKE_ARGS}
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_INSTALL_INCLUDEDIR=include
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_SHARED_LIBS=OFF
            -DBUILD_STATIC_LIBS=ON
            -DBUILD_CODEC=OFF
            -DBUILD_JPIP=OFF
            -DBUILD_VIEWER=OFF
            -DBUILD_JAVA=OFF
            -DBUILD_TESTING=OFF
            -DBUILD_DOC=OFF
            -DBUILD_THIRDPARTY=OFF
            -DCMAKE_POLICY_DEFAULT_CMP0091:STRING=NEW
            -DCMAKE_MSVC_RUNTIME_LIBRARY:STRING=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
            ${DEPS_PIC_CMAKE_ARGS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
        INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${CMAKE_BUILD_TYPE}
    )

    add_dependencies(${SR_CODEC_TARGET} deps-openjpeg)

    target_include_directories(${SR_CODEC_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps-install/include/openjpeg-2.5")
    target_link_directories(${SR_CODEC_TARGET} PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/deps-install/lib")
    target_compile_definitions(${SR_CODEC_TARGET} PRIVATE OPJ_STATIC)
    set(OPENJPEG_LIBRARIES openjp2)
endif()

if(SR_ENABLE_CODEC_OPENJPEG)
    target_compile_definitions(${SR_CODEC_TARGET} PUBLIC SR_ENABLE_CODEC_OPENJPEG=1)
endif()

# Order matters on GNU ld: tiff depends on jpeg & zlib, avif depends on aom.
set(DEPS_CODEC_LIBRARIES ${AVIF_LIBRARIES} ${TIFF_LIBRARIES} ${OPENJPEG_LIBRARIES} ${WebP_LIBRARIES} ${JPEG_LIBRARIES} ${PNG_LIBRARIES} ${ZLIB_LIBRARIES} ${JXL_LIBRARIES})
