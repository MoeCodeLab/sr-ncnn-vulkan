#include "sr_vulkan_c.h"
#include "sr_main.h"
#include "sr_anim.h"
#include "heif_image.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

struct sr_anim_decoder_s {
    SrAnimDecoder impl;
};

namespace {

#ifndef SR_CORE_VERSION
#define SR_CORE_VERSION "3.3.0"
#endif

static void copy_fixed_str(char* dst, size_t dst_cap, const std::string& src)
{
    if (!dst || dst_cap == 0)
        return;
    const size_t n = std::min(src.size(), dst_cap - 1);
    if (n > 0)
        std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

static size_t copy_out_str(char* out_buf, size_t buf_cap, const std::string& src)
{
    if (out_buf && buf_cap > 0)
    {
        const size_t n = std::min(src.size(), buf_cap - 1);
        if (n > 0)
            std::memcpy(out_buf, src.data(), n);
        out_buf[n] = '\0';
    }
    return src.size();
}

static char* dup_cstr(const std::string& src)
{
    if (src.empty())
        return nullptr;
    char* p = static_cast<char*>(std::malloc(src.size() + 1));
    if (!p)
        return nullptr;
    std::memcpy(p, src.data(), src.size());
    p[src.size()] = '\0';
    return p;
}

static int32_t map_error_code(const std::string& code)
{
    if (code.empty() || code == "ok")
        return SR_OK;
    if (code == "invalid_arg")
        return SR_ERR_INVALID_ARG;
    if (code == "oom")
        return SR_ERR_OOM;
    if (code == "unsupported")
        return SR_ERR_UNSUPPORTED;
    if (code == "io_error")
        return SR_ERR_IO;
    if (code == "model_error")
        return SR_ERR_MODEL;
    if (code == "device_lost")
        return SR_ERR_DEVICE_LOST;
    if (code == "internal_error")
        return SR_ERR_INTERNAL;
    return SR_ERR_GENERIC;
}

static SrEngine to_cpp_engine(sr_engine_t e)
{
    switch (e)
    {
    case SR_ENGINE_WAIFU2X:
        return SrEngine::Waifu2x;
    case SR_ENGINE_REALCUGAN:
        return SrEngine::RealCUGAN;
    case SR_ENGINE_REALSR:
        return SrEngine::RealSR;
    case SR_ENGINE_REALESRGAN:
    default:
        return SrEngine::RealESRGAN;
    }
}

static sr_engine_t to_c_engine(SrEngine e)
{
    switch (e)
    {
    case SrEngine::Waifu2x:
        return SR_ENGINE_WAIFU2X;
    case SrEngine::RealCUGAN:
        return SR_ENGINE_REALCUGAN;
    case SrEngine::RealSR:
        return SR_ENGINE_REALSR;
    case SrEngine::RealESRGAN:
    default:
        return SR_ENGINE_REALESRGAN;
    }
}

#if defined(_WIN32)
static bool utf8_to_wide(const char* utf8, std::wstring& out)
{
    out.clear();
    if (!utf8 || utf8[0] == '\0')
        return true;
    int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (needed <= 0)
    {
        // Fallback without strict flag for legacy inputs
        needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
        if (needed <= 0)
            return false;
    }
    out.resize(static_cast<size_t>(needed - 1));
    int written = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &out[0], needed);
    return written > 0;
}
#endif

static void fill_c_task_result(SrTaskResult& src, sr_task_result_t* dst)
{
    std::memset(dst, 0, sizeof(*dst));
    dst->data = static_cast<uint8_t*>(src.out);
    dst->data_size = src.outSize;
    src.out = nullptr;
    src.outSize = 0;

    copy_fixed_str(dst->format, sizeof(dst->format), src.format);
    copy_fixed_str(dst->in_format, sizeof(dst->in_format), src.inFormat);
    dst->in_width = src.inWidth;
    dst->in_height = src.inHeight;
    dst->out_width = src.outWidth;
    dst->out_height = src.outHeight;
    dst->bit_depth = src.bitDepth;
    dst->channels = src.channels;
    dst->model_index = src.modelIndex;
    dst->requested_model_index = src.requestedModelIndex;
    dst->is_animated = src.isAnimated ? 1 : 0;
    dst->back_id = src.callBack;
    dst->tick = src.tick;
    dst->decode_tick = src.decodeTick;
    dst->proc_tick = src.procTick;
    dst->encode_tick = src.encodeTick;
    dst->is_success = src.isSuc ? 1 : 0;
    copy_fixed_str(dst->error_code, sizeof(dst->error_code), src.errorCode.empty() ? (src.isSuc ? "ok" : "io_error") : src.errorCode);
    dst->error_message = dup_cstr(src.err);
}

static void fill_c_decode_raw_result(SrDecodeRawResult& src, sr_decode_raw_result_t* dst)
{
    std::memset(dst, 0, sizeof(*dst));
    dst->data = static_cast<uint8_t*>(src.data);
    dst->data_size = src.dataSize;
    src.data = nullptr;
    src.dataSize = 0;

    dst->width = src.width;
    dst->height = src.height;
    dst->channels = src.channels;
    copy_fixed_str(dst->pixel_format, sizeof(dst->pixel_format), src.pixelFormat);
    dst->orig_width = src.origWidth;
    dst->orig_height = src.origHeight;
    dst->bit_depth = src.bitDepth;
    dst->out_bit_depth = src.outBitDepth;
    dst->has_alpha = src.hasAlpha ? 1 : 0;
    copy_fixed_str(dst->format, sizeof(dst->format), src.format);
    dst->is_animated = src.isAnimated ? 1 : 0;
    dst->is_success = src.isSuc ? 1 : 0;
    copy_fixed_str(dst->error_code, sizeof(dst->error_code), src.errorCode.empty() ? (src.isSuc ? "ok" : "io_error") : src.errorCode);
    dst->error_message = dup_cstr(src.err);
}

static void fill_c_probe_result(const SrProbeResult& src, sr_probe_result_t* dst)
{
    std::memset(dst, 0, sizeof(*dst));
    copy_fixed_str(dst->format, sizeof(dst->format), src.format);
    dst->width = src.width;
    dst->height = src.height;
    dst->orig_width = src.origWidth;
    dst->orig_height = src.origHeight;
    dst->is_animated = src.isAnimated ? 1 : 0;
    dst->frame_count = src.frameCount;
    dst->has_alpha = src.hasAlpha ? 1 : 0;
    dst->bit_depth = src.bitDepth;
    dst->loop_count = src.loopCount;
    dst->orientation = src.orientation;
    dst->has_dispose_prev = src.hasDisposePrev ? 1 : 0;
    dst->is_success = src.isSuc ? 1 : 0;
    copy_fixed_str(dst->error_code, sizeof(dst->error_code), src.errorCode.empty() ? (src.isSuc ? "ok" : "unsupported") : src.errorCode);
    dst->error_message = dup_cstr(src.err);
}

static void fill_c_anim_frame(const SrAnimFrame& src, sr_anim_frame_t* dst, uint8_t* external_buf)
{
    std::memset(dst, 0, sizeof(*dst));
    if (src.status == SrAnimFrame::OK)
        dst->status = SR_ANIM_FRAME_OK;
    else if (src.status == SrAnimFrame::EOF_REACHED)
        dst->status = SR_ANIM_FRAME_EOF;
    else
        dst->status = SR_ANIM_FRAME_ERR;

    dst->used_external_buf = src.usedExternalBuf ? 1 : 0;
    if (src.status == SrAnimFrame::OK)
    {
        if (src.usedExternalBuf)
        {
            dst->pixels = external_buf;
            dst->pixels_size = static_cast<size_t>(src.width) * static_cast<size_t>(src.height) * static_cast<size_t>(src.channels);
        }
        else if (!src.pixels.empty())
        {
            uint8_t* copy = static_cast<uint8_t*>(std::malloc(src.pixels.size()));
            if (copy)
            {
                std::memcpy(copy, src.pixels.data(), src.pixels.size());
                dst->pixels = copy;
                dst->pixels_size = src.pixels.size();
            }
            else
            {
                dst->status = SR_ANIM_FRAME_ERR;
                copy_fixed_str(dst->error_code, sizeof(dst->error_code), "oom");
                dst->error_message = dup_cstr("out of memory");
                return;
            }
        }
    }

    dst->width = src.width;
    dst->height = src.height;
    dst->channels = src.channels;
    copy_fixed_str(dst->pixel_format, sizeof(dst->pixel_format), src.pixelFormat);
    dst->duration_ms = src.durationMs;
    dst->frame_index = src.frameIndex;
    copy_fixed_str(dst->error_code, sizeof(dst->error_code), src.errorCode.empty() ? "ok" : src.errorCode);
    dst->error_message = dup_cstr(src.err);
}

} // namespace

extern "C" {

uint32_t sr_c_abi_version(void)
{
    return SR_ABI_VERSION;
}

const char* sr_c_get_version(void)
{
    return SR_CORE_VERSION;
}

uint32_t sr_c_get_features(void)
{
    uint32_t flags = SR_FEATURE_SYNC_STOP;
#ifdef SR_ENABLE_CODEC_AVIF
    flags |= SR_FEATURE_AVIF_DECODE;
#endif
#if defined(SR_ENABLE_CODEC_AVIF) && defined(SR_ENABLE_AVIF_ENCODE)
    flags |= SR_FEATURE_AVIF_ENCODE;
#endif
#ifdef SR_ENABLE_CODEC_JXL
    flags |= SR_FEATURE_JXL;
#endif
#ifdef SR_ENABLE_CODEC_TIFF
    flags |= SR_FEATURE_TIFF;
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
    flags |= SR_FEATURE_OPENJPEG;
#endif
#ifdef SR_ENABLE_HEIF_PLUGIN
    flags |= SR_FEATURE_HEIF_PLUGIN;
#endif
#ifdef SR_BUILT_WITH_VULKAN
    flags |= SR_FEATURE_VULKAN;
#endif
    return flags;
}

int32_t sr_c_init(void)
{
    try
    {
        return sr_init();
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_set_thread_num(int32_t decode_num, int32_t proc_num, int32_t encode_num)
{
    try
    {
        return sr_set_thread_num(decode_num, proc_num, encode_num) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_init_set(int32_t gpu_id, int32_t cpu_num)
{
    try
    {
        return sr_init_set(gpu_id, cpu_num) == 0 ? SR_OK : SR_ERR_GENERIC;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_stop(int32_t wait)
{
    try
    {
        return sr_stop(wait != 0) == 0 ? SR_OK : SR_ERR_GENERIC;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_clear(void)
{
    try
    {
        return sr_clear() == 0 ? SR_OK : SR_ERR_NOT_INIT;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

sr_lifecycle_state_t sr_c_get_lifecycle_state(void)
{
    switch (sr_get_lifecycle_state())
    {
    case SrLifecycleState::INITED:
        return SR_STATE_INITED;
    case SrLifecycleState::READY:
        return SR_STATE_READY;
    case SrLifecycleState::STOPPING:
        return SR_STATE_STOPPING;
    case SrLifecycleState::UNINIT:
    default:
        return SR_STATE_UNINIT;
    }
}

int32_t sr_c_set_debug(int32_t enabled)
{
    return sr_set_debug(enabled != 0) == 0 ? SR_OK : SR_ERR_GENERIC;
}

size_t sr_c_get_last_error(char* out_buf, size_t buf_cap)
{
    try
    {
        return copy_out_str(out_buf, buf_cap, sr_get_error());
    }
    catch (...)
    {
        if (out_buf && buf_cap > 0)
            out_buf[0] = '\0';
        return 0;
    }
}

int32_t sr_c_get_gpu_count(void)
{
    try
    {
        std::vector<std::string> names;
        if (sr_get_gpu_info(names) != 0)
            return SR_ERR_NOT_INIT;
        return static_cast<int32_t>(names.size());
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

size_t sr_c_get_gpu_name(int32_t gpu_id, char* out_buf, size_t buf_cap)
{
    try
    {
        std::vector<std::string> names;
        if (gpu_id < 0 || sr_get_gpu_info(names) != 0 || static_cast<size_t>(gpu_id) >= names.size())
        {
            if (out_buf && buf_cap > 0)
                out_buf[0] = '\0';
            return 0;
        }
        return copy_out_str(out_buf, buf_cap, names[static_cast<size_t>(gpu_id)]);
    }
    catch (...)
    {
        if (out_buf && buf_cap > 0)
            out_buf[0] = '\0';
        return 0;
    }
}

int32_t sr_c_get_gpu_core_num(int32_t gpu_id)
{
    return sr_get_gpu_core_num(gpu_id);
}

int32_t sr_c_get_cpu_core_num(void)
{
    return sr_get_cpu_core_num();
}

int32_t sr_c_set_webp_quality(int32_t quality)
{
    return sr_set_webp_quality(quality) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_avif_quality(int32_t quality)
{
    return sr_set_avif_quality(quality) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_avif_speed(int32_t speed)
{
    return sr_set_avif_speed(speed) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_jpeg_quality(int32_t quality)
{
    return sr_set_jpeg_quality(quality) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_jxl_quality(int32_t quality)
{
    return sr_set_jxl_quality(quality) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_gif_quality(int32_t quality)
{
    return sr_set_gif_quality(quality) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_auto_transform(int32_t enabled)
{
    return sr_set_auto_transform(enabled != 0) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_realcugan_syncgap(int32_t syncgap)
{
    return sr_set_realcugan_syncgap(syncgap) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_set_max_decode_pixels(uint64_t max_pixels)
{
    return sr_set_max_decode_pixels(max_pixels) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

uint64_t sr_c_get_max_decode_pixels(void)
{
    return sr_get_max_decode_pixels();
}

int32_t sr_c_set_model_cache_size(int32_t max_cache)
{
    return sr_set_model_cache_size(max_cache) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_get_model_cache_size(void)
{
    return sr_get_model_cache_size();
}

int32_t sr_c_set_queue_limits(int32_t max_tasks, uint64_t max_bytes)
{
    return sr_set_queue_limits(max_tasks, max_bytes) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
}

int32_t sr_c_get_queue_limits(sr_queue_limits_t* out_limits)
{
    if (!out_limits)
        return SR_ERR_INVALID_ARG;
    SrQueueLimits ql;
    sr_get_queue_limits(ql);
    out_limits->max_tasks = ql.maxTasks;
    out_limits->max_bytes = ql.maxBytes;
    out_limits->inflight_tasks = ql.inflightTasks;
    out_limits->inflight_bytes = ql.inflightBytes;
    return SR_OK;
}

int32_t sr_c_set_model_path(const char* utf8_path)
{
    try
    {
        if (!utf8_path || utf8_path[0] == '\0')
        {
            sr_set_error("model path must not be empty");
            return SR_ERR_INVALID_ARG;
        }
#if defined(_WIN32)
        std::wstring wide;
        if (!utf8_to_wide(utf8_path, wide))
        {
            sr_set_error("failed to convert UTF-8 model path to UTF-16");
            return SR_ERR_INVALID_ARG;
        }
        return sr_init_path(wide.c_str()) == 0 ? SR_OK : SR_ERR_GENERIC;
#else
        return sr_init_path(utf8_path) == 0 ? SR_OK : SR_ERR_GENERIC;
#endif
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_register_model(
    const char* model_name,
    const char* model_dir_utf8,
    int32_t scale,
    int32_t prepadding,
    sr_engine_t engine,
    int32_t noise,
    const char* file_name)
{
    try
    {
        if (!model_name || model_name[0] == '\0')
        {
            sr_set_error("model_name must not be empty");
            return SR_ERR_INVALID_ARG;
        }
        sr_init_builtin_models();
        int idx = sr_register_model(
            model_name,
            model_dir_utf8 ? model_dir_utf8 : "",
            scale,
            prepadding,
            to_cpp_engine(engine),
            noise,
            (file_name && file_name[0] != '\0') ? file_name : nullptr,
            false);
        return idx > 0 ? idx : SR_ERR_INVALID_ARG;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_unregister_model(int32_t model_index)
{
    try
    {
        return sr_unregister_model(model_index) == 0 ? SR_OK : SR_ERR_INVALID_ARG;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

size_t sr_c_get_model_name(int32_t model_index, char* out_buf, size_t buf_cap)
{
    try
    {
        sr_init_builtin_models();
        std::string name = sr_get_model_name(model_index);
        if (name.empty())
        {
            if (out_buf && buf_cap > 0)
                out_buf[0] = '\0';
            return 0;
        }
        return copy_out_str(out_buf, buf_cap, name);
    }
    catch (...)
    {
        if (out_buf && buf_cap > 0)
            out_buf[0] = '\0';
        return 0;
    }
}

int32_t sr_c_find_model_by_name(const char* model_name)
{
    try
    {
        if (!model_name || model_name[0] == '\0')
            return SR_ERR_INVALID_ARG;
        sr_init_builtin_models();

        std::string query(model_name);
        if (query.size() > 9 && query.compare(0, 9, "SR_MODEL_") == 0)
            query.erase(0, 9);
        else if (query.size() > 6 && query.compare(0, 6, "MODEL_") == 0)
            query.erase(0, 6);

        bool want_tta = false;
        if (query.size() > 4 && query.compare(query.size() - 4, 4, "_TTA") == 0)
        {
            want_tta = true;
            query.erase(query.size() - 4);
        }

        std::vector<SrModelInfo> models = sr_get_model_list();
        for (size_t i = 0; i < models.size(); ++i)
        {
            if (models[i].name == query)
                return models[i].index + (want_tta ? 1 : 0);
        }
        sr_set_error("model name not found");
        return SR_ERR_MODEL;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_get_model_list(sr_model_info_t** out_list, size_t* out_count)
{
    try
    {
        if (!out_list || !out_count)
            return SR_ERR_INVALID_ARG;
        *out_list = nullptr;
        *out_count = 0;

        sr_init_builtin_models();
        std::vector<SrModelInfo> models = sr_get_model_list();
        if (models.empty())
            return SR_OK;

        sr_model_info_t* arr = static_cast<sr_model_info_t*>(std::calloc(models.size(), sizeof(sr_model_info_t)));
        if (!arr)
        {
            sr_set_error("out of memory");
            return SR_ERR_OOM;
        }

        for (size_t i = 0; i < models.size(); ++i)
        {
            const SrModelInfo& m = models[i];
            arr[i].index = m.index;
            arr[i].tta_index = m.index + 1;
            arr[i].name = dup_cstr(m.name);
            arr[i].model_dir = dup_cstr(m.modelDir);
            arr[i].file_name = dup_cstr(m.fileName);
            arr[i].engine = to_c_engine(m.engine);
            arr[i].scale = m.scale;
            arr[i].noise = m.noise;
            arr[i].prepadding = m.prepadding;
            arr[i].is_builtin = m.isBuiltin ? 1 : 0;
            arr[i].is_auto_route = (!m.heightRules.empty() || m.colorTargetModelIndex > 0 || m.grayTargetModelIndex > 0) ? 1 : 0;
        }

        *out_list = arr;
        *out_count = models.size();
        return SR_OK;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

void sr_c_model_list_free(sr_model_info_t* list, size_t count)
{
    if (!list)
        return;
    for (size_t i = 0; i < count; ++i)
    {
        std::free(list[i].name);
        std::free(list[i].model_dir);
        std::free(list[i].file_name);
    }
    std::free(list);
}

int32_t sr_c_add(
    const uint8_t* data,
    size_t size,
    int32_t back_id,
    int32_t model_index,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    int32_t quality_override)
{
    try
    {
        if (!data || size == 0 || size > static_cast<size_t>(UINT_MAX))
        {
            sr_set_error("invalid input data or size");
            return SR_ERR_INVALID_ARG;
        }
        unsigned char* copy = static_cast<unsigned char*>(std::malloc(size));
        if (!copy)
        {
            sr_set_error("out of memory");
            return SR_ERR_OOM;
        }
        std::memcpy(copy, data, size);
        int rc = sr_addData(
            copy,
            static_cast<unsigned int>(size),
            back_id,
            model_index,
            format ? format : "",
            static_cast<unsigned long>(out_width),
            static_cast<unsigned long>(out_height),
            scale,
            tile_size,
            quality_override);
        if (rc > 0)
            return rc;
        if (rc == -4)
            return SR_ERR_QUEUE_FULL;
        if (rc == -3)
            return SR_ERR_OOM;
        if (rc == -2)
            return SR_ERR_INVALID_ARG;
        return SR_ERR_GENERIC;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_load(sr_task_result_t* out_result, int32_t non_blocking)
{
    try
    {
        if (!out_result)
            return SR_ERR_INVALID_ARG;
        std::memset(out_result, 0, sizeof(*out_result));

        SrTaskResult res;
        int rc = sr_getData2(res, non_blocking ? 1u : 0u);
        if (rc == 0)
            return SR_ERR_WOULD_BLOCK;
        if (rc < 0)
            return SR_ERR_STOPPED;

        fill_c_task_result(res, out_result);
        return SR_OK;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_remove(const int32_t* back_ids, size_t count)
{
    try
    {
        if (!back_ids && count > 0)
            return SR_ERR_INVALID_ARG;
        std::set<int> ids;
        for (size_t i = 0; i < count; ++i)
            ids.insert(back_ids[i]);
        return sr_remove(ids) == 0 ? SR_OK : SR_ERR_NOT_INIT;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_remove_wait(const int32_t* back_ids, size_t count)
{
    try
    {
        if (!back_ids && count > 0)
            return SR_ERR_INVALID_ARG;
        std::set<int> ids;
        for (size_t i = 0; i < count; ++i)
            ids.insert(back_ids[i]);
        return sr_remove_wait(ids) == 0 ? SR_OK : SR_ERR_NOT_INIT;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_process(
    const uint8_t* data,
    size_t size,
    int32_t model_index,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    int32_t quality_override,
    sr_task_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0 || size > static_cast<size_t>(UINT_MAX))
        {
            sr_set_error("invalid arguments to sr_c_process");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        SrTaskResult res;
        int rc = sr_process(
            data,
            static_cast<unsigned int>(size),
            model_index,
            format ? format : "",
            static_cast<unsigned long>(out_width),
            static_cast<unsigned long>(out_height),
            scale,
            tile_size,
            res,
            quality_override);
        if (rc < 0)
        {
            if (res.out)
                std::free(res.out);
            return (sr_get_lifecycle_state() != SrLifecycleState::READY) ? SR_ERR_NOT_INIT : SR_ERR_INVALID_ARG;
        }
        fill_c_task_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_process_raw(
    const uint8_t* data,
    size_t size,
    int32_t width,
    int32_t height,
    int32_t channels,
    int32_t bit_depth,
    int32_t model_index,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    sr_task_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0)
        {
            sr_set_error("invalid arguments to sr_c_process_raw");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        SrTaskResult res;
        int rc = sr_process_raw(
            data,
            size,
            width,
            height,
            channels,
            bit_depth,
            model_index,
            static_cast<unsigned long>(out_width),
            static_cast<unsigned long>(out_height),
            scale,
            tile_size,
            res);
        if (rc < 0)
        {
            if (res.out)
                std::free(res.out);
            return (sr_get_lifecycle_state() != SrLifecycleState::READY) ? SR_ERR_NOT_INIT : SR_ERR_INVALID_ARG;
        }
        fill_c_task_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_convert(
    const uint8_t* data,
    size_t size,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    int32_t auto_transform_override,
    int32_t quality_override,
    sr_task_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0 || size > static_cast<size_t>(UINT_MAX))
        {
            sr_set_error("invalid arguments to sr_c_convert");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        SrTaskResult res;
        sr_convert(
            data,
            static_cast<unsigned int>(size),
            format ? format : "",
            static_cast<unsigned long>(out_width),
            static_cast<unsigned long>(out_height),
            res,
            auto_transform_override,
            quality_override);
        fill_c_task_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_convert_slices(
    const uint8_t* data,
    size_t size,
    const int32_t* order,
    size_t order_len,
    int32_t reverse_num,
    const char* axis,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    int32_t auto_transform_override,
    int32_t quality_override,
    sr_task_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0 || size > static_cast<size_t>(UINT_MAX) || (!order && order_len > 0))
        {
            sr_set_error("invalid arguments to sr_c_convert_slices");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        std::vector<int> order_vec;
        if (order && order_len > 0)
        {
            order_vec.reserve(order_len);
            for (size_t i = 0; i < order_len; ++i)
                order_vec.push_back(order[i]);
        }

        SrTaskResult res;
        sr_convert_slices(
            data,
            static_cast<unsigned int>(size),
            order_vec,
            reverse_num,
            axis ? axis : "y",
            format ? format : "",
            static_cast<unsigned long>(out_width),
            static_cast<unsigned long>(out_height),
            res,
            auto_transform_override,
            quality_override);
        fill_c_task_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_decode_raw(
    const uint8_t* data,
    size_t size,
    int32_t max_edge,
    int32_t max_width,
    int32_t max_height,
    int32_t auto_transform_override,
    const char* pixel_format,
    int32_t bit_depth,
    sr_decode_raw_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0 || size > static_cast<size_t>(UINT_MAX))
        {
            sr_set_error("invalid arguments to sr_c_decode_raw");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        SrDecodeRawResult res;
        sr_decode_raw(
            data,
            static_cast<unsigned int>(size),
            max_edge,
            auto_transform_override,
            res,
            max_width,
            max_height,
            pixel_format ? pixel_format : "auto",
            bit_depth);
        fill_c_decode_raw_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_probe(
    const uint8_t* data,
    size_t size,
    int32_t auto_transform_override,
    sr_probe_result_t* out_result)
{
    try
    {
        if (!out_result || !data || size == 0 || size > static_cast<size_t>(UINT_MAX))
        {
            sr_set_error("invalid arguments to sr_c_probe");
            return SR_ERR_INVALID_ARG;
        }
        std::memset(out_result, 0, sizeof(*out_result));

        SrProbeResult res;
        sr_probe(data, static_cast<unsigned int>(size), auto_transform_override, res);
        fill_c_probe_result(res, out_result);
        return out_result->is_success ? SR_OK : map_error_code(out_result->error_code);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

void sr_c_task_result_free(sr_task_result_t* result)
{
    if (!result)
        return;
    std::free(result->data);
    std::free(result->error_message);
    std::memset(result, 0, sizeof(*result));
}

void sr_c_decode_raw_result_free(sr_decode_raw_result_t* result)
{
    if (!result)
        return;
    std::free(result->data);
    std::free(result->error_message);
    std::memset(result, 0, sizeof(*result));
}

void sr_c_probe_result_free(sr_probe_result_t* result)
{
    if (!result)
        return;
    std::free(result->error_message);
    std::memset(result, 0, sizeof(*result));
}

sr_anim_decoder_t* sr_c_anim_create(
    const uint8_t* data,
    size_t size,
    int32_t max_edge,
    int32_t max_width,
    int32_t max_height,
    int32_t auto_transform_override,
    const char* pixel_format)
{
    try
    {
        sr_anim_decoder_t* handle = new (std::nothrow) sr_anim_decoder_t();
        if (!handle)
        {
            sr_set_error("out of memory");
            return nullptr;
        }
        handle->impl.init(
            data,
            size,
            max_edge,
            max_width,
            max_height,
            auto_transform_override,
            pixel_format ? pixel_format : "rgba");
        return handle;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return nullptr;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return nullptr;
    }
}

int32_t sr_c_anim_get_snapshot(sr_anim_decoder_t* dec, sr_anim_snapshot_t* out_snapshot)
{
    try
    {
        if (!dec || !out_snapshot)
            return SR_ERR_INVALID_ARG;
        std::memset(out_snapshot, 0, sizeof(*out_snapshot));

        SrAnimSnapshot snap = dec->impl.getSnapshot();
        out_snapshot->is_valid = snap.isValid ? 1 : 0;
        copy_fixed_str(out_snapshot->format, sizeof(out_snapshot->format), snap.format);
        out_snapshot->width = snap.width;
        out_snapshot->height = snap.height;
        out_snapshot->orig_width = snap.origWidth;
        out_snapshot->orig_height = snap.origHeight;
        out_snapshot->is_animated = snap.isAnimated ? 1 : 0;
        out_snapshot->frame_count = snap.frameCount;
        out_snapshot->loop_count = snap.loopCount;
        copy_fixed_str(out_snapshot->error_code, sizeof(out_snapshot->error_code), snap.errorCode.empty() ? "ok" : snap.errorCode);
        out_snapshot->error_message = dup_cstr(snap.error);
        return snap.isValid ? SR_OK : map_error_code(snap.errorCode);
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

void sr_c_anim_snapshot_free(sr_anim_snapshot_t* snapshot)
{
    if (!snapshot)
        return;
    std::free(snapshot->error_message);
    std::memset(snapshot, 0, sizeof(*snapshot));
}

size_t sr_c_anim_expected_out_bytes(sr_anim_decoder_t* dec)
{
    if (!dec)
        return 0;
    return dec->impl.expectedOutBytes();
}

int32_t sr_c_anim_next_frame(sr_anim_decoder_t* dec, sr_anim_frame_t* out_frame)
{
    try
    {
        if (!dec || !out_frame)
            return SR_ERR_INVALID_ARG;
        SrAnimFrame f = dec->impl.nextFrame();
        fill_c_anim_frame(f, out_frame, nullptr);
        if (out_frame->status == SR_ANIM_FRAME_ERR)
            return map_error_code(out_frame->error_code);
        return SR_OK;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_anim_next_frame_into(
    sr_anim_decoder_t* dec,
    uint8_t* external_buf,
    size_t external_buf_size,
    sr_anim_frame_t* out_frame)
{
    try
    {
        if (!dec || !out_frame || (!external_buf && external_buf_size > 0))
            return SR_ERR_INVALID_ARG;
        SrAnimFrame f = dec->impl.nextFrameInto(external_buf, external_buf_size);
        fill_c_anim_frame(f, out_frame, external_buf);
        if (out_frame->status == SR_ANIM_FRAME_ERR)
            return map_error_code(out_frame->error_code);
        return SR_OK;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

void sr_c_anim_frame_free(sr_anim_frame_t* frame)
{
    if (!frame)
        return;
    if (!frame->used_external_buf)
        std::free(frame->pixels);
    std::free(frame->error_message);
    std::memset(frame, 0, sizeof(*frame));
}

int32_t sr_c_anim_set_target_size(
    sr_anim_decoder_t* dec,
    int32_t max_width,
    int32_t max_height,
    int32_t max_edge)
{
    try
    {
        if (!dec)
            return SR_ERR_INVALID_ARG;
        return dec->impl.setTargetSize(max_width, max_height, max_edge) ? SR_OK : SR_ERR_GENERIC;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_anim_reset(sr_anim_decoder_t* dec)
{
    try
    {
        if (!dec)
            return SR_ERR_INVALID_ARG;
        return dec->impl.reset() ? SR_OK : SR_ERR_GENERIC;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

void sr_c_anim_close(sr_anim_decoder_t* dec)
{
    if (!dec)
        return;
    try
    {
        dec->impl.close();
    }
    catch (...)
    {
    }
}

void sr_c_anim_destroy(sr_anim_decoder_t* dec)
{
    if (!dec)
        return;
    try
    {
        delete dec;
    }
    catch (...)
    {
    }
}

int32_t sr_c_register_heif_library(const char* utf8_path)
{
    try
    {
        std::string err;
        bool ok = sr_register_heif_library(utf8_path, err);
        if (!ok && !err.empty())
            sr_set_error(err.c_str());
        return ok ? SR_OK : SR_ERR_UNSUPPORTED;
    }
    catch (const std::exception& e)
    {
        sr_set_error(e.what());
        return SR_ERR_INTERNAL;
    }
    catch (...)
    {
        sr_set_error("unknown internal error");
        return SR_ERR_INTERNAL;
    }
}

int32_t sr_c_has_heif_plugin(void)
{
    try
    {
        return sr_has_heif_plugin() ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
}

size_t sr_c_get_heif_version(char* out_buf, size_t buf_cap)
{
    try
    {
        return copy_out_str(out_buf, buf_cap, sr_get_heif_version());
    }
    catch (...)
    {
        if (out_buf && buf_cap > 0)
            out_buf[0] = '\0';
        return 0;
    }
}

} /* extern "C" */
