#include "heif_image.h"
#include "common_image.h"

#ifndef SR_ENABLE_HEIF_PLUGIN

bool sr_register_heif_library(const char*, std::string& err)
{
    err = "HEIF dynamic plugin support is disabled in this build";
    return false;
}

bool sr_has_heif_plugin()
{
    return false;
}

std::string sr_get_heif_version()
{
    return std::string();
}

bool probe_heif(const uint8_t*, size_t, SrProbeResult&, bool& matched_sig, bool)
{
    matched_sig = false;
    return false;
}

bool load_heif(Task&)
{
    return false;
}

#else // SR_ENABLE_HEIF_PLUGIN

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#endif

namespace {

struct SrHeifError
{
    int code;
    int subcode;
    const char* message;
};

struct SrHeifDecodingOptionsHeader
{
    uint8_t version;
    uint8_t ignore_transformations;
};

static constexpr int SR_HEIF_COLORSPACE_RGB = 1;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RGB = 10;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RGBA = 11;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RRGGBB_BE = 12;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RRGGBBAA_BE = 13;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RRGGBB_LE = 14;
static constexpr int SR_HEIF_CHROMA_INTERLEAVED_RRGGBBAA_LE = 15;
static constexpr int SR_HEIF_CHANNEL_INTERLEAVED = 10;
static constexpr uint32_t SR_HEIF_PROFILE_PROF = 0x70726f66u; // 'prof'
static constexpr uint32_t SR_HEIF_PROFILE_RICC = 0x72494343u; // 'rICC'

struct SrHeifApi
{
    using FnGetVersion = const char* (*)();
    using FnInit = SrHeifError (*)(void*);
    using FnContextAlloc = void* (*)();
    using FnContextFree = void (*)(void*);
    using FnContextSetMaxImageSize = void (*)(void*, int);
    using FnContextSetMaxThreads = void (*)(void*, int);
    using FnContextReadMem = SrHeifError (*)(void*, const void*, size_t, const void*);
    using FnContextGetPrimary = SrHeifError (*)(void*, void**);
    using FnHandleRelease = void (*)(const void*);
    using FnHandleGetInt = int (*)(const void*);
    using FnHandleGetProfileType = uint32_t (*)(const void*);
    using FnHandleGetProfileSize = size_t (*)(const void*);
    using FnHandleGetProfileData = SrHeifError (*)(const void*, void*);
    using FnDecOptAlloc = void* (*)();
    using FnDecOptFree = void (*)(void*);
    using FnDecodeImage = SrHeifError (*)(const void*, void**, int, int, const void*);
    using FnImageRelease = void (*)(const void*);
    using FnImageGetInt = int (*)(const void*, int);
    using FnImageGetPlane = const uint8_t* (*)(const void*, int, int*);

    bool loaded = false;
    bool autoTried = false;
    std::string loadedPath;
    std::string version;
#if defined(_WIN32)
    HMODULE handle = NULL;
#else
    void* handle = nullptr;
#endif

    FnGetVersion get_version = nullptr;
    FnInit init = nullptr;
    FnContextAlloc context_alloc = nullptr;
    FnContextFree context_free = nullptr;
    FnContextSetMaxImageSize set_max_image_size = nullptr;
    FnContextSetMaxThreads set_max_threads = nullptr;
    FnContextReadMem read_from_memory = nullptr;
    FnContextGetPrimary get_primary_handle = nullptr;
    FnHandleRelease handle_release = nullptr;
    FnHandleGetInt handle_get_width = nullptr;
    FnHandleGetInt handle_get_height = nullptr;
    FnHandleGetInt handle_get_ispe_width = nullptr;
    FnHandleGetInt handle_get_ispe_height = nullptr;
    FnHandleGetInt handle_has_alpha = nullptr;
    FnHandleGetInt handle_get_luma_bpp = nullptr;
    FnHandleGetProfileType handle_get_profile_type = nullptr;
    FnHandleGetProfileSize handle_get_profile_size = nullptr;
    FnHandleGetProfileData handle_get_profile_data = nullptr;
    FnDecOptAlloc dec_opt_alloc = nullptr;
    FnDecOptFree dec_opt_free = nullptr;
    FnDecodeImage decode_image = nullptr;
    FnImageRelease image_release = nullptr;
    FnImageGetInt image_get_width = nullptr;
    FnImageGetInt image_get_height = nullptr;
    FnImageGetPlane image_get_plane = nullptr;
};

static std::mutex g_heif_mutex;
static SrHeifApi g_heif_api;

template <typename Fn>
static Fn sr_heif_sym(
#if defined(_WIN32)
    HMODULE h,
#else
    void* h,
#endif
    const char* name)
{
#if defined(_WIN32)
    return reinterpret_cast<Fn>(GetProcAddress(h, name));
#else
    return reinterpret_cast<Fn>(dlsym(h, name));
#endif
}

static bool sr_heif_try_load_locked(SrHeifApi& api, const std::string& libPath, std::string& err)
{
    if (libPath.empty())
    {
        err = "empty heif library path";
        return false;
    }

#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, libPath.c_str(), -1, NULL, 0);
    if (wlen <= 0)
    {
        err = "invalid utf-8 heif library path";
        return false;
    }
    std::wstring wpath(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, libPath.c_str(), -1, &wpath[0], wlen);

    HMODULE h = LoadLibraryExW(wpath.c_str(), NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h)
        h = LoadLibraryW(wpath.c_str());
    if (!h)
    {
        err = "failed to load libheif shared library: " + libPath;
        return false;
    }
#else
    void* h = dlopen(libPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h)
    {
        const char* dlerr = dlerror();
        err = dlerr ? std::string(dlerr) : ("failed to load libheif shared library: " + libPath);
        return false;
    }
#endif

    SrHeifApi tmp;
    tmp.handle = h;
    tmp.get_version = sr_heif_sym<SrHeifApi::FnGetVersion>(h, "heif_get_version");
    tmp.init = sr_heif_sym<SrHeifApi::FnInit>(h, "heif_init");
    tmp.context_alloc = sr_heif_sym<SrHeifApi::FnContextAlloc>(h, "heif_context_alloc");
    tmp.context_free = sr_heif_sym<SrHeifApi::FnContextFree>(h, "heif_context_free");
    tmp.set_max_image_size = sr_heif_sym<SrHeifApi::FnContextSetMaxImageSize>(h, "heif_context_set_maximum_image_size_limit");
    tmp.set_max_threads = sr_heif_sym<SrHeifApi::FnContextSetMaxThreads>(h, "heif_context_set_max_decoding_threads");
    tmp.read_from_memory = sr_heif_sym<SrHeifApi::FnContextReadMem>(h, "heif_context_read_from_memory_without_copy");
    tmp.get_primary_handle = sr_heif_sym<SrHeifApi::FnContextGetPrimary>(h, "heif_context_get_primary_image_handle");
    tmp.handle_release = sr_heif_sym<SrHeifApi::FnHandleRelease>(h, "heif_image_handle_release");
    tmp.handle_get_width = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_get_width");
    tmp.handle_get_height = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_get_height");
    tmp.handle_get_ispe_width = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_get_ispe_width");
    tmp.handle_get_ispe_height = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_get_ispe_height");
    tmp.handle_has_alpha = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_has_alpha_channel");
    tmp.handle_get_luma_bpp = sr_heif_sym<SrHeifApi::FnHandleGetInt>(h, "heif_image_handle_get_luma_bits_per_pixel");
    tmp.handle_get_profile_type = sr_heif_sym<SrHeifApi::FnHandleGetProfileType>(h, "heif_image_handle_get_color_profile_type");
    tmp.handle_get_profile_size = sr_heif_sym<SrHeifApi::FnHandleGetProfileSize>(h, "heif_image_handle_get_raw_color_profile_size");
    tmp.handle_get_profile_data = sr_heif_sym<SrHeifApi::FnHandleGetProfileData>(h, "heif_image_handle_get_raw_color_profile");
    tmp.dec_opt_alloc = sr_heif_sym<SrHeifApi::FnDecOptAlloc>(h, "heif_decoding_options_alloc");
    tmp.dec_opt_free = sr_heif_sym<SrHeifApi::FnDecOptFree>(h, "heif_decoding_options_free");
    tmp.decode_image = sr_heif_sym<SrHeifApi::FnDecodeImage>(h, "heif_decode_image");
    tmp.image_release = sr_heif_sym<SrHeifApi::FnImageRelease>(h, "heif_image_release");
    tmp.image_get_width = sr_heif_sym<SrHeifApi::FnImageGetInt>(h, "heif_image_get_width");
    tmp.image_get_height = sr_heif_sym<SrHeifApi::FnImageGetInt>(h, "heif_image_get_height");
    tmp.image_get_plane = sr_heif_sym<SrHeifApi::FnImageGetPlane>(h, "heif_image_get_plane_readonly");

    if (!tmp.context_alloc || !tmp.context_free || !tmp.read_from_memory ||
        !tmp.get_primary_handle || !tmp.handle_release ||
        !tmp.handle_get_width || !tmp.handle_get_height ||
        !tmp.handle_has_alpha || !tmp.decode_image ||
        !tmp.image_release || !tmp.image_get_plane)
    {
#if defined(_WIN32)
        FreeLibrary(h);
#else
        dlclose(h);
#endif
        err = "shared library is missing required libheif C ABI symbols";
        return false;
    }

    if (tmp.init)
    {
        SrHeifError ierr = tmp.init(nullptr);
        if (ierr.code != 0)
        {
            // Copy error message BEFORE unloading the module so we never read a
            // string owned by an already-unloaded DLL/shared object.
            err = (ierr.message && ierr.message[0] != '\0') ? std::string(ierr.message) : "heif_init failed";
#if defined(_WIN32)
            FreeLibrary(h);
#else
            dlclose(h);
#endif
            return false;
        }
    }
    if (tmp.get_version)
    {
        const char* ver = tmp.get_version();
        if (ver)
            tmp.version = ver;
    }
    tmp.loadedPath = libPath;
    tmp.loaded = true;
    tmp.autoTried = true;

    // Keep any previously loaded library handle alive for process lifetime so concurrent
    // callers holding a snapshotted SrHeifApi never call through an unloaded module.
    if (api.loaded && api.handle && api.handle != h)
    {
        static std::vector<void*> s_retired_handles;
        s_retired_handles.push_back(reinterpret_cast<void*>(api.handle));
    }

    api = tmp;
    return true;
}

static bool sr_heif_snapshot_api(SrHeifApi& outApi)
{
    std::lock_guard<std::mutex> lock(g_heif_mutex);
    if (g_heif_api.loaded)
    {
        outApi = g_heif_api;
        return true;
    }
    if (g_heif_api.autoTried)
        return false;
    g_heif_api.autoTried = true;

    std::string dummyErr;
    const char* envPath = std::getenv("SR_VULKAN_HEIF_LIB");
    if (envPath && envPath[0] != '\0')
    {
        if (sr_heif_try_load_locked(g_heif_api, envPath, dummyErr))
        {
            outApi = g_heif_api;
            return true;
        }
    }

#if defined(_WIN32)
    static const char* kCandidates[] = { "heif.dll", "libheif.dll" };
#elif defined(__APPLE__) && TARGET_OS_IOS
    // Both signed frameworks are embedded in the host app at build time.
    static const char* kCandidates[] = {
        "@executable_path/Frameworks/heif.framework/heif",
        "@rpath/heif.framework/heif"
    };
#elif defined(__APPLE__)
    static const char* kCandidates[] = {
        "@loader_path/libheif.1.dylib",
        "@executable_path/../Frameworks/libheif.1.dylib",
        "libheif.1.dylib",
        "libheif.dylib",
        "/opt/homebrew/lib/libheif.1.dylib",
        "/usr/local/lib/libheif.1.dylib"
    };
#elif defined(__ANDROID__)
    static const char* kCandidates[] = { "libheif.so" };
#else
    static const char* kCandidates[] = { "libheif.so.1", "libheif.so" };
#endif

    for (const char* name : kCandidates)
    {
        if (sr_heif_try_load_locked(g_heif_api, name, dummyErr))
        {
            outApi = g_heif_api;
            return true;
        }
    }
    return false;
}

static bool sr_is_heif_brand(const uint8_t* b)
{
    return std::memcmp(b, "heic", 4) == 0 ||
           std::memcmp(b, "heix", 4) == 0 ||
           std::memcmp(b, "hevc", 4) == 0 ||
           std::memcmp(b, "hevx", 4) == 0 ||
           std::memcmp(b, "heim", 4) == 0 ||
           std::memcmp(b, "heis", 4) == 0 ||
           std::memcmp(b, "hevm", 4) == 0 ||
           std::memcmp(b, "hevs", 4) == 0;
}

static bool sr_is_heif_candidate(const uint8_t* data, size_t size, bool& is_strict_brand)
{
    is_strict_brand = false;
    if (!data || size < 12)
        return false;
    if (std::memcmp(data + 4, "ftyp", 4) != 0)
        return false;

    uint32_t raw_box_size = sr_read_be32(data);
    uint32_t box_size = 0;
    if (raw_box_size == 0)
        box_size = static_cast<uint32_t>(std::min<size_t>(size, 128u));
    else if (raw_box_size < 12)
        return false;
    else
        box_size = static_cast<uint32_t>(std::min<size_t>(raw_box_size, std::min<size_t>(size, 128u)));

    const uint8_t* major = data + 8;
    if (std::memcmp(major, "avif", 4) == 0 || std::memcmp(major, "avis", 4) == 0)
        return false;

    if (sr_is_heif_brand(major))
    {
        is_strict_brand = true;
        return true;
    }

    bool has_mif1 = (std::memcmp(major, "mif1", 4) == 0 || std::memcmp(major, "miaf", 4) == 0);
    for (uint32_t off = 16; off + 4 <= box_size; off += 4)
    {
        const uint8_t* cb = data + off;
        if (sr_is_heif_brand(cb))
        {
            is_strict_brand = true;
            return true;
        }
        if (std::memcmp(cb, "mif1", 4) == 0 || std::memcmp(cb, "miaf", 4) == 0)
            has_mif1 = true;
    }

    if (std::memcmp(major, "mp41", 4) == 0 || std::memcmp(major, "mp42", 4) == 0 ||
        std::memcmp(major, "isom", 4) == 0 || std::memcmp(major, "qt  ", 4) == 0)
        return false;

    return has_mif1;
}

} // namespace

bool sr_register_heif_library(const char* path, std::string& err)
{
    std::lock_guard<std::mutex> lock(g_heif_mutex);
    if (!path || path[0] == '\0')
    {
        err = "heif library path must not be empty";
        return false;
    }
    if (g_heif_api.loaded && g_heif_api.loadedPath == path)
        return true;
    return sr_heif_try_load_locked(g_heif_api, path, err);
}

bool sr_has_heif_plugin()
{
    SrHeifApi api;
    return sr_heif_snapshot_api(api);
}

std::string sr_get_heif_version()
{
    SrHeifApi api;
    if (!sr_heif_snapshot_api(api))
        return std::string();
    return api.version;
}

struct SrHeifContextGuard
{
    const SrHeifApi& api;
    void* ptr;
    SrHeifContextGuard(const SrHeifApi& a, void* p) : api(a), ptr(p) {}
    ~SrHeifContextGuard()
    {
        if (ptr && api.context_free)
            api.context_free(ptr);
    }
    SrHeifContextGuard(const SrHeifContextGuard&) = delete;
    SrHeifContextGuard& operator=(const SrHeifContextGuard&) = delete;
};

struct SrHeifHandleGuard
{
    const SrHeifApi& api;
    void* ptr;
    SrHeifHandleGuard(const SrHeifApi& a, void* p) : api(a), ptr(p) {}
    ~SrHeifHandleGuard()
    {
        if (ptr && api.handle_release)
            api.handle_release(ptr);
    }
    SrHeifHandleGuard(const SrHeifHandleGuard&) = delete;
    SrHeifHandleGuard& operator=(const SrHeifHandleGuard&) = delete;
};

struct SrHeifDecOptGuard
{
    const SrHeifApi& api;
    void* ptr;
    SrHeifDecOptGuard(const SrHeifApi& a, void* p) : api(a), ptr(p) {}
    ~SrHeifDecOptGuard()
    {
        if (ptr && api.dec_opt_free)
            api.dec_opt_free(ptr);
    }
    SrHeifDecOptGuard(const SrHeifDecOptGuard&) = delete;
    SrHeifDecOptGuard& operator=(const SrHeifDecOptGuard&) = delete;
};

struct SrHeifImageGuard
{
    const SrHeifApi& api;
    void* ptr;
    SrHeifImageGuard(const SrHeifApi& a, void* p) : api(a), ptr(p) {}
    ~SrHeifImageGuard()
    {
        if (ptr && api.image_release)
            api.image_release(ptr);
    }
    SrHeifImageGuard(const SrHeifImageGuard&) = delete;
    SrHeifImageGuard& operator=(const SrHeifImageGuard&) = delete;
};

static inline std::string sr_heif_copy_err(const SrHeifError& herr, const char* fallback)
{
    return (herr.message && herr.message[0] != '\0') ? std::string(herr.message) : std::string(fallback);
}

static inline void sr_heif_query_dims(const SrHeifApi& api, void* handle, bool autoTransform, int& outW, int& outH)
{
    outW = api.handle_get_width(handle);
    outH = api.handle_get_height(handle);
    if (!autoTransform && api.handle_get_ispe_width && api.handle_get_ispe_height)
    {
        int iw = api.handle_get_ispe_width(handle);
        int ih = api.handle_get_ispe_height(handle);
        if (iw > 0 && ih > 0)
        {
            outW = iw;
            outH = ih;
        }
    }
}

bool probe_heif(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig, bool autoTransform)
{
    bool strictBrand = false;
    if (!sr_is_heif_candidate(data, size, strictBrand))
        return false;

    SrHeifApi api;
    if (!sr_heif_snapshot_api(api))
    {
        if (strictBrand)
        {
            matched_sig = true;
            out.err = "HEIF/HEIC decoding requires sr-vulkan-plugin-heif (or system libheif)";
            out.errorCode = "unsupported";
        }
        return false;
    }

    void* ctx = api.context_alloc();
    if (!ctx)
    {
        matched_sig = strictBrand;
        out.err = "failed to allocate libheif context";
        out.errorCode = "oom";
        return false;
    }
    SrHeifContextGuard ctxGuard(api, ctx);

    SrHeifError herr = api.read_from_memory(ctx, data, size, nullptr);
    if (herr.code != 0)
    {
        // Copy error message BEFORE ctxGuard releases ctx.
        std::string msg = sr_heif_copy_err(herr, "failed to parse heif container");
        if (strictBrand)
        {
            matched_sig = true;
            out.err = std::move(msg);
            out.errorCode = "io_error";
        }
        return false;
    }

    void* handle = nullptr;
    herr = api.get_primary_handle(ctx, &handle);
    if (herr.code != 0 || !handle)
    {
        SrHeifHandleGuard staleHandleGuard(api, handle);
        // Copy error message BEFORE handle/ctx guards release them.
        std::string msg = sr_heif_copy_err(herr, "failed to get primary heif image");
        if (strictBrand)
        {
            matched_sig = true;
            out.err = std::move(msg);
            out.errorCode = "io_error";
        }
        return false;
    }
    SrHeifHandleGuard handleGuard(api, handle);

    int w = 0;
    int h = 0;
    sr_heif_query_dims(api, handle, autoTransform, w, h);
    int hasAlpha = api.handle_has_alpha(handle);
    int bpp = api.handle_get_luma_bpp ? api.handle_get_luma_bpp(handle) : 8;
    if (bpp <= 0)
        bpp = 8;

    if (w <= 0 || h <= 0)
    {
        matched_sig = true;
        out.err = "invalid heif dimensions";
        out.errorCode = "io_error";
        return false;
    }

    matched_sig = true;
    out.format = "heic";
    out.origWidth = w;
    out.origHeight = h;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = (hasAlpha != 0);
    out.bitDepth = bpp;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

bool load_heif(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* data = static_cast<const uint8_t*>(v.fileDate);
    const size_t size = static_cast<size_t>(v.fileSize);
    bool strictBrand = false;
    if (!sr_is_heif_candidate(data, size, strictBrand))
        return false;

    SrHeifApi api;
    if (!sr_heif_snapshot_api(api))
    {
        if (strictBrand)
        {
            v.err = "HEIF/HEIC decoding requires sr-vulkan-plugin-heif (or system libheif)";
            v.err_code = "unsupported";
        }
        return false;
    }

    void* ctx = api.context_alloc();
    if (!ctx)
    {
        v.err = "failed to allocate libheif context";
        v.err_code = "oom";
        return false;
    }
    SrHeifContextGuard ctxGuard(api, ctx);

    if (api.set_max_threads)
        api.set_max_threads(ctx, 1);
    if (api.set_max_image_size)
        api.set_max_image_size(ctx, static_cast<int>(SR_MAX_DECODE_DIM));

    SrHeifError herr = api.read_from_memory(ctx, data, size, nullptr);
    if (herr.code != 0)
    {
        // Copy error message BEFORE ctxGuard releases ctx.
        std::string msg = sr_heif_copy_err(herr, "failed to parse heif container");
        if (strictBrand)
        {
            v.err = std::move(msg);
            v.err_code = "io_error";
        }
        return false;
    }

    void* handle = nullptr;
    herr = api.get_primary_handle(ctx, &handle);
    if (herr.code != 0 || !handle)
    {
        SrHeifHandleGuard staleHandleGuard(api, handle);
        // Copy error message BEFORE handle/ctx guards release them.
        std::string msg = sr_heif_copy_err(herr, "failed to get primary heif image");
        if (strictBrand)
        {
            v.err = std::move(msg);
            v.err_code = "io_error";
        }
        return false;
    }
    SrHeifHandleGuard handleGuard(api, handle);

    int expectedW = 0;
    int expectedH = 0;
    sr_heif_query_dims(api, handle, v.auto_transfom, expectedW, expectedH);

    if (expectedW <= 0 || expectedH <= 0 ||
        !sr_check_decode_dims(static_cast<uint64_t>(expectedW), static_cast<uint64_t>(expectedH), v.err, v.err_code))
    {
        if (v.err.empty())
        {
            v.err = "invalid heif dimensions";
            v.err_code = "io_error";
        }
        return false;
    }

    const bool hasAlpha = (api.handle_has_alpha(handle) != 0);
    const int channels = hasAlpha ? 4 : 3;
    int srcBpp = api.handle_get_luma_bpp ? api.handle_get_luma_bpp(handle) : 8;
    if (srcBpp <= 0)
        srcBpp = 8;
    const bool highBitDepth = (srcBpp > 8);

    if (api.handle_get_profile_type && api.handle_get_profile_size && api.handle_get_profile_data)
    {
        uint32_t ptype = api.handle_get_profile_type(handle);
        if (ptype == SR_HEIF_PROFILE_PROF || ptype == SR_HEIF_PROFILE_RICC)
        {
            size_t psize = api.handle_get_profile_size(handle);
            if (psize > 0 && psize <= 16u * 1024u * 1024u)
            {
                std::vector<uint8_t> icc(psize);
                SrHeifError perr = api.handle_get_profile_data(handle, icc.data());
                if (perr.code == 0 && sr_is_valid_rgb_icc(icc.data(), icc.size()))
                    v.iccProfile = std::move(icc);
            }
        }
    }

    void* decOpt = nullptr;
    if (!v.auto_transfom && api.dec_opt_alloc && api.dec_opt_free)
    {
        decOpt = api.dec_opt_alloc();
        if (decOpt)
        {
            SrHeifDecodingOptionsHeader* hdr = static_cast<SrHeifDecodingOptionsHeader*>(decOpt);
            if (hdr->version >= 1)
                hdr->ignore_transformations = 1;
        }
    }
    SrHeifDecOptGuard decOptGuard(api, decOpt);

    int chroma = 0;
    if (highBitDepth)
    {
        if (sr_is_little_endian())
            chroma = hasAlpha ? SR_HEIF_CHROMA_INTERLEAVED_RRGGBBAA_LE : SR_HEIF_CHROMA_INTERLEAVED_RRGGBB_LE;
        else
            chroma = hasAlpha ? SR_HEIF_CHROMA_INTERLEAVED_RRGGBBAA_BE : SR_HEIF_CHROMA_INTERLEAVED_RRGGBB_BE;
    }
    else
    {
        chroma = hasAlpha ? SR_HEIF_CHROMA_INTERLEAVED_RGBA : SR_HEIF_CHROMA_INTERLEAVED_RGB;
    }

    void* img = nullptr;
    herr = api.decode_image(handle, &img, SR_HEIF_COLORSPACE_RGB, chroma, decOpt);
    SrHeifImageGuard imgGuard(api, img);

    if (herr.code != 0 || !img)
    {
        // Copy error message BEFORE img/decOpt/handle/ctx guards release them.
        v.err = sr_heif_copy_err(herr, "failed to decode heif image");
        if (herr.code == 3)
            v.err_code = "oom";
        else if (herr.code == 4 || herr.code == 6)
            v.err_code = "unsupported";
        else
            v.err_code = "io_error";
        return false;
    }

    int outW = api.image_get_width ? api.image_get_width(img, SR_HEIF_CHANNEL_INTERLEAVED) : expectedW;
    int outH = api.image_get_height ? api.image_get_height(img, SR_HEIF_CHANNEL_INTERLEAVED) : expectedH;
    int stride = 0;
    const uint8_t* plane = api.image_get_plane(img, SR_HEIF_CHANNEL_INTERLEAVED, &stride);
    if (!plane || outW <= 0 || outH <= 0 || stride <= 0 ||
        !sr_check_decode_dims(static_cast<uint64_t>(outW), static_cast<uint64_t>(outH), v.err, v.err_code))
    {
        if (v.err.empty())
        {
            v.err = "invalid decoded heif plane";
            v.err_code = "io_error";
        }
        return false;
    }

    const size_t bytesPerSample = highBitDepth ? 2u : 1u;
    const size_t rowBytes = static_cast<size_t>(outW) * static_cast<size_t>(channels) * bytesPerSample;
    if (static_cast<size_t>(stride) < rowBytes)
    {
        v.err = "unexpected heif plane stride";
        v.err_code = "io_error";
        return false;
    }

    std::unique_ptr<ncnn::Mat> mat(new ncnn::Mat());
    mat->create(outW, outH, static_cast<size_t>(channels) * bytesPerSample, channels);
    if (mat->empty())
    {
        v.err = "failed to allocate heif output buffer";
        v.err_code = "oom";
        return false;
    }

    if (!highBitDepth)
    {
        uint8_t* dst = static_cast<uint8_t*>(mat->data);
        for (int y = 0; y < outH; ++y)
        {
            std::memcpy(dst + static_cast<size_t>(y) * rowBytes,
                        plane + static_cast<size_t>(y) * static_cast<size_t>(stride),
                        rowBytes);
        }
        v.bitDepth = 8;
        v.inBitDepth = 8;
    }
    else
    {
        const int shiftBits = std::min(std::max(srcBpp, 9), 16);
        const uint32_t maxVal = (1u << shiftBits) - 1u;
        uint16_t* dst = static_cast<uint16_t*>(mat->data);
        const size_t samplesPerRow = static_cast<size_t>(outW) * static_cast<size_t>(channels);
        for (int y = 0; y < outH; ++y)
        {
            const uint16_t* srcRow = reinterpret_cast<const uint16_t*>(plane + static_cast<size_t>(y) * static_cast<size_t>(stride));
            uint16_t* dstRow = dst + static_cast<size_t>(y) * samplesPerRow;
            if (shiftBits == 16)
            {
                std::memcpy(dstRow, srcRow, rowBytes);
            }
            else
            {
                for (size_t i = 0; i < samplesPerRow; ++i)
                {
                    uint32_t val = srcRow[i];
                    if (val > maxVal) val = maxVal;
                    dstRow[i] = static_cast<uint16_t>((val * 65535u + (maxVal / 2u)) / maxVal);
                }
            }
        }
        v.bitDepth = 16;
        v.inBitDepth = shiftBits;
    }

    v.inImage.push_back(mat.get());
    mat.release();
    v.inFrame.push_back(100);
    v.isAnimated = false;
    v.loop_count = 1;
    v.load_format = "heic";
    if (v.save_format.empty())
        v.save_format = "png";
    return true;
}

#endif // SR_ENABLE_HEIF_PLUGIN
