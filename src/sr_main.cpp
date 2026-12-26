#include "sr_main.h"
#include "sr_internal.h"
#include "sr_model.h"
#include "sr_pipeline.h"

#include <atomic>
#include <csignal>
#include <cstdarg>
#include <thread>

std::atomic<bool> IsExitFlag(false);

static std::mutex g_mutex;
static std::mutex g_lifecycle_mutex;
static std::condition_variable g_lifecycle_cv;
static std::mutex g_stop_thread_mutex;
static std::thread g_stop_thread;
static SrLifecycleState g_lifecycle_state = SrLifecycleState::UNINIT;
static bool g_lifecycle_transitioning = false;
static int g_active_sync_calls = 0;
static bool g_gpu_instance_created = false;
static std::atomic<bool> g_sync_only_mode(false);

static std::string ErrMsg;

static std::atomic<int> GpuId(0);
static int TotalJobsProc = 0;
static int TotalJobsDecode = 0;
static int TotalJobsEncode = 0;
static std::atomic<int> NumThreads(1);

static std::atomic<int> GlobalWebpQuality(80);
static std::atomic<bool> GlobalAutoTransform(true);
static std::atomic<bool> IsDebug(false);

bool sr_lifecycle_try_acquire(bool requireReady)
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    bool ok = requireReady
        ? (g_lifecycle_state == SrLifecycleState::READY && !g_lifecycle_transitioning)
        : ((g_lifecycle_state == SrLifecycleState::INITED || g_lifecycle_state == SrLifecycleState::READY) && !g_lifecycle_transitioning);
    if (ok)
    {
        ++g_active_sync_calls;
        return true;
    }
    return false;
}

void sr_lifecycle_release()
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    --g_active_sync_calls;
    if (g_active_sync_calls == 0)
    {
        g_lifecycle_cv.notify_all();
    }
}

int sr_get_runtime_gpu_id()
{
    return GpuId.load();
}

int sr_get_runtime_num_threads()
{
    return NumThreads.load();
}

bool sr_is_sync_only_mode()
{
    return g_sync_only_mode.load();
}

int sr_get_global_webp_quality()
{
    return GlobalWebpQuality.load();
}

static std::atomic<int> GlobalAvifQuality(75);
static std::atomic<int> GlobalAvifSpeed(6);
static std::atomic<int> GlobalJpegQuality(85);
static std::atomic<int> GlobalJxlQuality(90);
static std::atomic<int> GlobalGifQuality(90);

int sr_get_global_avif_quality()
{
    return GlobalAvifQuality.load();
}

int sr_get_global_avif_speed()
{
    return GlobalAvifSpeed.load();
}

int sr_get_global_jpeg_quality()
{
    return GlobalJpegQuality.load();
}

int sr_get_global_jxl_quality()
{
    return GlobalJxlQuality.load();
}

int sr_get_global_gif_quality()
{
    return GlobalGifQuality.load();
}

int sr_set_avif_quality(int quality)
{
    if (quality < 1 || quality > 100)
    {
        sr_set_error("avif quality must be in range 1..100");
        return -1;
    }
    GlobalAvifQuality.store(quality);
    return 0;
}

int sr_set_avif_speed(int speed)
{
    if (speed < 0 || speed > 10)
    {
        sr_set_error("avif speed must be in range 0..10");
        return -1;
    }
    GlobalAvifSpeed.store(speed);
    return 0;
}

int sr_set_jpeg_quality(int quality)
{
    if (quality < 1 || quality > 100)
    {
        sr_set_error("jpeg quality must be in range 1..100");
        return -1;
    }
    GlobalJpegQuality.store(quality);
    return 0;
}

int sr_set_jxl_quality(int quality)
{
    if (quality < 1 || quality > 100)
    {
        sr_set_error("jxl quality must be in range 1..100");
        return -1;
    }
    GlobalJxlQuality.store(quality);
    return 0;
}

int sr_set_gif_quality(int quality)
{
    if (quality < 1 || quality > 100)
    {
        sr_set_error("gif quality must be in range 1..100");
        return -1;
    }
    GlobalGifQuality.store(quality);
    return 0;
}

bool sr_get_global_auto_transform()
{
    return GlobalAutoTransform.load();
}

void sr_fill_task_result(Task& v, SrTaskResult& result, bool preserve_file_data)
{
    result.callBack = v.callBack;
    result.inFormat = v.load_format;
    result.inWidth = v.inWidth;
    result.inHeight = v.inHeight;
    result.outWidth = v.outWidth;
    result.outHeight = v.outHeight;
    result.modelIndex = v.modelIndex;
    result.requestedModelIndex = v.hasRequestedModelIndex ? v.requestedModelIndex : v.modelIndex;
    result.isAnimated = v.isAnimated;
    if (preserve_file_data)
    {
        v.fileDate = NULL;
    }
    else if (v.fileDate)
    {
        free(v.fileDate);
        v.fileDate = NULL;
    }
    v.clear_in_image();
    v.clear_out_image();
    v.iccProfile.clear();

    result.decodeTick = v.decode_tick;
    result.procTick = v.proc_tick;
    result.encodeTick = v.encode_tick;
    result.isSuc = v.isSuc;

    if (!v.isSuc)
    {
        if (v.out)
        {
            free(v.out);
            v.out = NULL;
        }
        result.out = NULL;
        result.outSize = 0;
        result.format.clear();
        result.outWidth = 0;
        result.outHeight = 0;
        result.bitDepth = 0;
        result.channels = 0;
        result.tick = 0;
        result.err = v.err;
        result.errorCode = (!v.err_code.empty() && v.err_code != "ok") ? v.err_code : "io_error";
        sr_set_error(v.err.c_str());
        return;
    }
    result.out = v.out;
    result.outSize = static_cast<size_t>(v.outSize);
    v.out = NULL;
    result.format = v.save_format;
    result.bitDepth = v.bitDepth;
    result.tick = v.all_tick;
    result.err.clear();
    result.errorCode = "ok";
}

static void sr_finalize_stop()
{
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() { return g_active_sync_calls == 0; });
    }

    sr_pipeline_join_and_clear();
    sr_model_reset_custom_and_cache();
    sr_pipeline_clear_queues();

    TotalJobsDecode = 0;
    TotalJobsProc = 0;
    TotalJobsEncode = 0;
    g_sync_only_mode.store(false);

    if (g_gpu_instance_created)
    {
        ncnn::destroy_gpu_instance();
        g_gpu_instance_created = false;
    }

    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_state = SrLifecycleState::UNINIT;
        g_lifecycle_transitioning = false;
    }
    g_lifecycle_cv.notify_all();
}

static void sr_join_pending_stop_thread()
{
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lock(g_stop_thread_mutex);
        if (g_stop_thread.joinable())
        {
            if (g_stop_thread.get_id() == std::this_thread::get_id())
                return;
            toJoin = std::move(g_stop_thread);
        }
    }
    if (toJoin.joinable())
    {
        toJoin.join();
    }
}

static void* sr_to_stop(void* args)
{
    (void)args;
    sr_finalize_stop();
    return 0;
}

SrLifecycleState sr_get_lifecycle_state()
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    return g_lifecycle_state;
}

bool sr_is_init()
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    return g_lifecycle_state == SrLifecycleState::INITED || g_lifecycle_state == SrLifecycleState::READY;
}

bool sr_is_init_set()
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    return g_lifecycle_state == SrLifecycleState::READY;
}

int sr_get_gpu_info(std::vector<std::string>& outNames)
{
    SrLifecycleCallGuard guard(false);
    if (!guard.acquired)
    {
        return -1;
    }
    int gpu_count = ncnn::get_gpu_count();
    outNames.clear();
    if (gpu_count > 0)
    {
        outNames.reserve(static_cast<size_t>(gpu_count));
        for (int i = 0; i < gpu_count; ++i)
        {
            const char* name = ncnn::get_gpu_info(i).device_name();
            outNames.push_back(name ? name : "");
        }
    }
    return 0;
}

int sr_get_gpu_core_num(int gpuId)
{
    SrLifecycleCallGuard guard(false);
    if (!guard.acquired)
    {
        return 0;
    }
    int gpu_count = ncnn::get_gpu_count();
    if (gpu_count <= 0 || gpuId < 0 || gpuId >= gpu_count)
    {
        return 0;
    }
    return ncnn::get_gpu_info(gpuId).compute_queue_count();
}

int sr_get_cpu_core_num()
{
    SrLifecycleCallGuard guard(false);
    if (!guard.acquired)
    {
        return 0;
    }
    return ncnn::get_cpu_count();
}

int sr_init()
{
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() {
            return !g_lifecycle_transitioning && g_lifecycle_state != SrLifecycleState::STOPPING;
        });
        if (g_lifecycle_state == SrLifecycleState::INITED || g_lifecycle_state == SrLifecycleState::READY)
        {
            return 0;
        }
        g_lifecycle_transitioning = true;
    }

    sr_join_pending_stop_thread();

    IsExitFlag = false;
    int sts = ncnn::create_gpu_instance();
    g_gpu_instance_created = (sts == 0);

    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_state = SrLifecycleState::INITED;
        g_lifecycle_transitioning = false;
    }
    g_lifecycle_cv.notify_all();
    return sts;
}

int sr_set_thread_num(int decodeThreadNum, int procThreadNum, int encodeThreadNum)
{
    if (decodeThreadNum < 0 || decodeThreadNum > 128 || procThreadNum < 0 || procThreadNum > 128 || encodeThreadNum < 0 || encodeThreadNum > 128)
    {
        sr_set_error("invalid thread num params");
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (g_lifecycle_transitioning || g_lifecycle_state != SrLifecycleState::INITED)
    {
        sr_set_error("invalid lifecycle state for setThreadNum");
        return -1;
    }
    TotalJobsProc = procThreadNum;
    TotalJobsDecode = decodeThreadNum;
    TotalJobsEncode = encodeThreadNum;
    g_sync_only_mode.store(decodeThreadNum == 0 && procThreadNum == 0 && encodeThreadNum == 0);
    return 0;
}

int sr_init_set(int gpuId2, int cpuNum)
{
    if (cpuNum < 0 || cpuNum > 128)
    {
        sr_set_error("invalid cpu num params");
        return -1;
    }

    bool syncOnly = false;
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() { return !g_lifecycle_transitioning; });
        if (g_lifecycle_state == SrLifecycleState::READY)
        {
            return 0;
        }
        if (g_lifecycle_state != SrLifecycleState::INITED)
        {
            sr_set_error("sr_vulkan not init");
            return -1;
        }
        g_lifecycle_transitioning = true;
        syncOnly = g_sync_only_mode.load();
    }

    auto rollbackTransition = []() {
        {
            std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
            g_lifecycle_transitioning = false;
        }
        g_lifecycle_cv.notify_all();
    };

    int jobs_proc = cpuNum;

    int cpu_count = std::max(1, ncnn::get_cpu_count());
    int gpu_count = ncnn::get_gpu_count();
    if (gpu_count == 0) gpuId2 = -1;

    if (gpuId2 < -1 || gpuId2 >= gpu_count)
    {
        sr_set_error("invalid gpu device index params");
        rollbackTransition();
        return -1;
    }

    if (syncOnly)
    {
        TotalJobsDecode = 0;
        TotalJobsProc = 0;
        TotalJobsEncode = 0;
    }
    else
    {
        if (TotalJobsDecode <= 0) { TotalJobsDecode = 1; }
        if (TotalJobsEncode <= 0) { TotalJobsEncode = 1; }
        if (TotalJobsProc <= 0) { TotalJobsProc = 1; }
    }

    if (gpuId2 == -1)
    {
        jobs_proc = std::min(jobs_proc, cpu_count);
        if (jobs_proc <= 0) { jobs_proc = std::max(1, cpu_count / 2); }
        NumThreads.store(jobs_proc);
    }
    else
    {
        (void)ncnn::get_gpu_info(gpuId2).compute_queue_count();
        NumThreads.store(1);
    }
    sr_init_builtin_models();
    int modelLen = static_cast<int>(sr_get_model_list().size());
    sr_printf(stdout, "[SR_VULKAN] init thread num, decode:%d, proc:%d, encode:%d, model num:%d\n", TotalJobsDecode, TotalJobsProc, TotalJobsEncode, modelLen);

    IsExitFlag = false;
    GpuId.store(gpuId2);
    sr_model_clear_cache();

    if (!syncOnly)
    {
        sr_pipeline_start(TotalJobsDecode, TotalJobsProc, TotalJobsEncode);
    }

    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_state = SrLifecycleState::READY;
        g_lifecycle_transitioning = false;
    }
    g_lifecycle_cv.notify_all();
    return 0;
}

int sr_stop(bool wait)
{
    int decodeJobs = 0;
    int encodeJobs = 0;
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() { return !g_lifecycle_transitioning; });
        if (g_lifecycle_state == SrLifecycleState::UNINIT)
        {
            lock.unlock();
            if (wait)
            {
                sr_join_pending_stop_thread();
            }
            return 0;
        }
        if (g_lifecycle_state == SrLifecycleState::STOPPING)
        {
            if (wait)
            {
                g_lifecycle_cv.wait(lock, []() { return g_lifecycle_state == SrLifecycleState::UNINIT; });
                lock.unlock();
                sr_join_pending_stop_thread();
            }
            return 0;
        }
        g_lifecycle_state = SrLifecycleState::STOPPING;
        IsExitFlag = true;
        decodeJobs = TotalJobsDecode;
        encodeJobs = TotalJobsEncode;
    }

    sr_join_pending_stop_thread();
    sr_pipeline_signal_stop(decodeJobs, encodeJobs);

    if (wait)
    {
        sr_finalize_stop();
    }
    else
    {
#if SR_HAS_EXCEPTIONS
        try
        {
            std::lock_guard<std::mutex> lock(g_stop_thread_mutex);
            g_stop_thread = std::thread(sr_to_stop, nullptr);
        }
        catch (...)
        {
            sr_finalize_stop();
        }
#else
        std::lock_guard<std::mutex> lock(g_stop_thread_mutex);
        g_stop_thread = std::thread(sr_to_stop, nullptr);
#endif
    }
    return 0;
}

int sr_set_debug(bool isdebug)
{
    IsDebug.store(isdebug);
    return 0;
}

int sr_set_webp_quality(int webp_quality)
{
    GlobalWebpQuality.store(webp_quality);
    return 0;
}

int sr_set_auto_transform(bool isAutoTransform)
{
    GlobalAutoTransform.store(isAutoTransform);
    return 0;
}

int sr_printf(void* p, const char* fmt, ...)
{
    if (IsDebug.load())
    {
        FILE* f = (FILE*)p;
        va_list vargs;
        int result;
        va_start(vargs, fmt);
        result = vfprintf(f, fmt, vargs);
        va_end(vargs);
        return result;
    }
    return 0;
}

int sr_printf(void* p, const wchar_t* fmt, ...)
{
    if (IsDebug.load())
    {
        FILE* f = (FILE*)p;
        va_list vargs;
        int result;
        va_start(vargs, fmt);
        result = vfwprintf(f, fmt, vargs);
        va_end(vargs);
        return result;
    }
    return 0;
}

static std::atomic<uint64_t> g_max_decode_pixels(SR_DEFAULT_MAX_DECODE_PIXELS);
static thread_local std::string tl_err_msg;
static thread_local bool tl_has_err = false;

int sr_set_max_decode_pixels(uint64_t maxPixels)
{
    if (maxPixels == 0)
    {
        g_max_decode_pixels.store(SR_DEFAULT_MAX_DECODE_PIXELS);
        return 0;
    }
    if (maxPixels > SR_MAX_DECODE_DIM * SR_MAX_DECODE_DIM)
    {
        sr_set_error("maxDecodePixels exceeds maximum limit");
        return -1;
    }
    g_max_decode_pixels.store(maxPixels);
    return 0;
}

uint64_t sr_get_max_decode_pixels()
{
    return g_max_decode_pixels.load();
}

void sr_set_error(const char* err)
{
    const char* safe_err = err ? err : "";
    tl_err_msg = safe_err;
    tl_has_err = true;
    std::lock_guard<std::mutex> lock(g_mutex);
    ErrMsg = safe_err;
}

std::string sr_get_error()
{
    if (tl_has_err)
    {
        return tl_err_msg;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    return ErrMsg;
}

void signal_handler(int signum)
{
    (void)signum;
}
