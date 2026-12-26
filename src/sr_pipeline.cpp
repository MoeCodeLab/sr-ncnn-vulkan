#include "sr_pipeline.h"
#include "sr_internal.h"
#include "sr_codec.h"
#include "sr_model.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>

static constexpr uint64_t SR_MAX_OUTPUT_DIM = 65536ULL;
static constexpr uint64_t SR_MAX_OUTPUT_BYTES = 2ULL * 1024ULL * 1024ULL * 1024ULL;
static constexpr int SR_MAX_SCALE_RUN_COUNT = 4;

static bool sr_compute_target_dims(int inW, int inH, float scale, unsigned long& toW, unsigned long& toH, std::string& err)
{
    if (inW <= 0 || inH <= 0)
    {
        err = "invalid input dimensions";
        return false;
    }
    if (toH <= 0 || toW <= 0)
    {
        if (!std::isfinite(scale) || scale <= 0.0f)
        {
            err = "invalid scale params";
            return false;
        }
        double targetW = std::ceil(static_cast<double>(scale) * static_cast<double>(inW));
        double targetH = std::ceil(static_cast<double>(scale) * static_cast<double>(inH));
        if (!std::isfinite(targetW) || !std::isfinite(targetH) ||
            targetW < 1.0 || targetH < 1.0 ||
            targetW > static_cast<double>(SR_MAX_OUTPUT_DIM) ||
            targetH > static_cast<double>(SR_MAX_OUTPUT_DIM))
        {
            err = "target output dimensions exceed maximum supported limit";
            return false;
        }
        toW = static_cast<unsigned long>(targetW);
        toH = static_cast<unsigned long>(targetH);
    }
    if (toW > SR_MAX_OUTPUT_DIM || toH > SR_MAX_OUTPUT_DIM)
    {
        err = "target output dimensions exceed maximum supported limit";
        return false;
    }
    return true;
}

static void sr_trim_frames_for_single_frame_format(Task& v)
{
    v.isAnimated = v.isAnimated || (v.inImage.size() > 1);
    if (sr_format_is_single_frame(v.save_format) && v.inImage.size() > 1)
    {
        ncnn::Mat* first = v.inImage.front();
        v.inImage.pop_front();
        v.clear_in_image();
        v.inImage.push_back(first);
        if (v.inFrame.size() > 1)
            v.inFrame.resize(1);
    }
}

static TaskQueue Todecode;
static TaskQueue Toproc;
static TaskQueue Toencode;
static TaskQueue Tosave;

static std::mutex g_queue_budget_mutex;
static int g_queue_max_tasks = 0;
static uint64_t g_queue_max_bytes = 0;
static size_t g_queue_inflight_tasks = 0;
static uint64_t g_queue_inflight_bytes = 0;

SrQueueReservation::SrQueueReservation(size_t b) : bytes(b), active(false) {}

SrQueueReservation::~SrQueueReservation()
{
    if (!active)
        return;
    std::lock_guard<std::mutex> lock(g_queue_budget_mutex);
    if (g_queue_inflight_tasks > 0)
        --g_queue_inflight_tasks;
    if (g_queue_inflight_bytes >= bytes)
        g_queue_inflight_bytes -= bytes;
    else
        g_queue_inflight_bytes = 0;
}

void SrQueueReservation::update_bytes(size_t newBytes)
{
    if (!active)
        return;
    std::lock_guard<std::mutex> lock(g_queue_budget_mutex);
    if (g_queue_inflight_bytes >= bytes)
        g_queue_inflight_bytes -= bytes;
    else
        g_queue_inflight_bytes = 0;
    bytes = newBytes;
    g_queue_inflight_bytes += bytes;
}

static std::shared_ptr<SrQueueReservation> sr_queue_try_reserve(size_t bytes)
{
    // Allocate reservation object BEFORE mutating global counters so an allocation
    // failure (std::bad_alloc) can never leak inflightTasks/inflightBytes.
    std::shared_ptr<SrQueueReservation> reservation = std::make_shared<SrQueueReservation>(bytes);
    std::lock_guard<std::mutex> lock(g_queue_budget_mutex);
    if (g_queue_max_tasks > 0 && g_queue_inflight_tasks >= static_cast<size_t>(g_queue_max_tasks))
    {
        return nullptr;
    }
    if (g_queue_max_bytes > 0 && (bytes > g_queue_max_bytes || g_queue_inflight_bytes > g_queue_max_bytes - bytes))
    {
        return nullptr;
    }
    ++g_queue_inflight_tasks;
    g_queue_inflight_bytes += bytes;
    reservation->active = true;
    return reservation;
}

int sr_set_queue_limits(int maxTasks, uint64_t maxBytes)
{
    if (maxTasks < 0)
    {
        sr_set_error("maxTasks must be >= 0");
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_queue_budget_mutex);
    g_queue_max_tasks = maxTasks;
    g_queue_max_bytes = maxBytes;
    return 0;
}

void sr_get_queue_limits(SrQueueLimits& out)
{
    std::lock_guard<std::mutex> lock(g_queue_budget_mutex);
    out.maxTasks = g_queue_max_tasks;
    out.maxBytes = g_queue_max_bytes;
    out.inflightTasks = static_cast<int>(std::min<size_t>(g_queue_inflight_tasks, static_cast<size_t>(INT_MAX)));
    out.inflightBytes = g_queue_inflight_bytes;
}

static std::vector<ncnn::Thread*> ProcThreads;
static std::vector<ncnn::Thread*> OtherThreads;
static std::atomic<int> AutoTaskId(1);

static const char* sr_proc_error_to_code(int proc_err)
{
    switch (proc_err)
    {
    case SR_PROC_OK:
        return "ok";
    case SR_PROC_ERR_OOM:
    case SR_PROC_ERR_VK_OUT_OF_HOST_MEMORY:
        return "oom";
    case SR_PROC_ERR_VK_DEVICE_LOST:
        return "device_lost";
    default:
        return "model_error";
    }
}

static bool sr_run_inference(Task& v, const SuperResolution* waifu2x, bool tta_mode, LoadThreadParams* ltp)
{
    struct timespec start;
    timespec_get(&start, TIME_UTC);

    int gpuId = sr_get_runtime_gpu_id();
    const char* name = (gpuId >= 0) ? ncnn::get_gpu_info(gpuId).device_name() : "cpu";
    int thread_id = ltp ? ltp->thread_id : -1;

    if (v.toH <= 0 || v.toW <= 0)
    {
        sr_printf(stdout, "[SR_VULKAN] start encode thread: %d, imageId :%d, gpu:%s, format:%s, model:%s, noise:%d, scale:%d, to_scale:%.2f, tta:%d, tileSize:%d, to_tile:%d\n",
            thread_id, v.callBack, name, v.save_format.c_str(), waifu2x->mode_name.c_str(), waifu2x->noise, waifu2x->scale, v.scale, tta_mode, waifu2x->tilesize, v.tileSize);
    }
    else
    {
        sr_printf(stdout, "[SR_VULKAN] start encode thread: %d, imageId :%d, gpu:%s, format:%s, model:%s, noise:%d, scale:%d, to_size:%lu_%lu, tta:%d, tileSize:%d, to_tile:%d\n",
            thread_id, v.callBack, name, v.save_format.c_str(), waifu2x->mode_name.c_str(), waifu2x->noise, waifu2x->scale, v.toW, v.toH, tta_mode, waifu2x->tilesize, v.tileSize);
    }

    int scale_run_count = 1;
    int frame = 0;
    uint64_t total_out_bytes = 0;
    for (std::list<ncnn::Mat*>::iterator in = v.inImage.begin(); in != v.inImage.end(); in++)
    {
        frame++;
        if (!*in || (*in)->empty() || (*in)->w <= 0 || (*in)->h <= 0)
        {
            v.clear_out_image();
            v.clear_in_image();
            v.err = "invalid empty image frame";
            v.err_code = "io_error";
            sr_set_error(v.err.c_str());
            v.isSuc = false;
            v.update_proc_ms(start);
            return false;
        }
        ncnn::Mat& inimage = **in;
        if (in == v.inImage.begin())
        {
            std::string dimErr;
            if (!sr_compute_target_dims(inimage.w, inimage.h, v.scale, v.toW, v.toH, dimErr))
            {
                v.clear_out_image();
                v.clear_in_image();
                v.err = dimErr;
                v.err_code = "invalid_arg";
                sr_set_error(v.err.c_str());
                v.isSuc = false;
                v.update_proc_ms(start);
                return false;
            }

            scale_run_count = 1;

            if (waifu2x->scale <= 1)
            {
                scale_run_count = 1;
            }
            else if (v.toH > 0 && v.toW > 0 && inimage.h > 0 && inimage.w > 0)
            {
                double ratioW = static_cast<double>(v.toW) / static_cast<double>(inimage.w);
                double ratioH = static_cast<double>(v.toH) / static_cast<double>(inimage.h);
                double maxRatio = std::max(1.0, std::max(ratioW, ratioH));
                scale_run_count = static_cast<int>(std::ceil(std::log(maxRatio) / std::log(static_cast<double>(waifu2x->scale))));
                scale_run_count = std::max(scale_run_count, 1);
                if (scale_run_count > SR_MAX_SCALE_RUN_COUNT)
                {
                    v.clear_out_image();
                    v.clear_in_image();
                    v.err = "target output scale requires too many inference passes";
                    v.err_code = "invalid_arg";
                    sr_set_error(v.err.c_str());
                    v.isSuc = false;
                    v.update_proc_ms(start);
                    return false;
                }
            }
        }
        uint64_t outW64 = static_cast<uint64_t>(inimage.w);
        uint64_t outH64 = static_cast<uint64_t>(inimage.h);
        const uint64_t modelScale = static_cast<uint64_t>(std::max(1, waifu2x->scale));
        bool dimOverflow = false;
        for (int s = 0; s < scale_run_count; ++s)
        {
            outW64 *= modelScale;
            outH64 *= modelScale;
            if (outW64 > SR_MAX_OUTPUT_DIM || outH64 > SR_MAX_OUTPUT_DIM ||
                outW64 > static_cast<uint64_t>(INT_MAX) || outH64 > static_cast<uint64_t>(INT_MAX) ||
                outW64 * outH64 > SR_MAX_OUTPUT_BYTES / std::max<uint64_t>(1ULL, static_cast<uint64_t>(inimage.elemsize)))
            {
                dimOverflow = true;
                break;
            }
        }
        if (dimOverflow)
        {
            v.clear_out_image();
            v.clear_in_image();
            v.err = "target output dimensions exceed maximum supported limit";
            v.err_code = "invalid_arg";
            sr_set_error(v.err.c_str());
            v.isSuc = false;
            v.update_proc_ms(start);
            return false;
        }
        const uint64_t frame_out_bytes = outW64 * outH64 * static_cast<uint64_t>(inimage.elemsize);
        if (frame_out_bytes > SR_MAX_OUTPUT_BYTES || total_out_bytes > SR_MAX_OUTPUT_BYTES - frame_out_bytes)
        {
            v.clear_out_image();
            v.clear_in_image();
            v.err = "animated output frames exceed maximum memory limit";
            v.err_code = "oom";
            sr_set_error(v.err.c_str());
            v.isSuc = false;
            v.update_proc_ms(start);
            return false;
        }
        total_out_bytes += frame_out_bytes;
        int toW = static_cast<int>(outW64);
        int toH = static_cast<int>(outH64);
        std::unique_ptr<ncnn::Mat> outimage(new ncnn::Mat(toW, toH, (size_t)inimage.elemsize, inimage.elempack));
        if (outimage->empty())
        {
            v.clear_out_image();
            v.clear_in_image();
            v.err = "failed to allocate output buffer";
            v.err_code = "oom";
            sr_set_error(v.err.c_str());
            v.isSuc = false;
            v.update_proc_ms(start);
            return false;
        }

        for (int i = 0; i < scale_run_count; i++)
        {
            if (i == scale_run_count - 1)
            {
                sr_printf(stdout, "[SR_VULKAN] start encode thread:%d, imageId :%d, count:%d, frame:%d, h:%d->%d, w:%d->%d \n",
                    thread_id, v.callBack, i + 1, frame, inimage.h, outimage->h, inimage.w, outimage->w);
                int ret = waifu2x->process(inimage, *outimage, v.tileSize, tta_mode);
                if (ret == 0 && inimage.elempack == 4 && waifu2x->scale > 1)
                {
                    sr_upscale_alpha_seamless(inimage, *outimage, waifu2x->scale);
                }
                inimage.release();
                if (ret != 0)
                {
                    v.clear_out_image();
                    v.clear_in_image();
                    v.err = sr_format_process_error(ret, gpuId);
                    v.err_code = sr_proc_error_to_code(ret);
                    sr_set_error(v.err.c_str());
                    v.isSuc = false;
                    v.update_proc_ms(start);
                    return false;
                }
            }
            else
            {
                ncnn::Mat tmpimage(inimage.w * waifu2x->scale, inimage.h * waifu2x->scale, (size_t)inimage.elemsize, inimage.elempack);
                if (tmpimage.empty())
                {
                    v.clear_out_image();
                    v.clear_in_image();
                    v.err = "failed to allocate intermediate buffer";
                    v.err_code = "oom";
                    sr_set_error(v.err.c_str());
                    v.isSuc = false;
                    v.update_proc_ms(start);
                    return false;
                }
                sr_printf(stdout, "[SR_VULKAN] start encode thread:%d, imageId :%d, count:%d, frame:%d, h:%d->%d, w:%d->%d \n",
                    thread_id, v.callBack, i + 1, frame, inimage.h, tmpimage.h, inimage.w, tmpimage.w);
                int ret = waifu2x->process(inimage, tmpimage, v.tileSize, tta_mode);
                if (ret == 0 && inimage.elempack == 4 && waifu2x->scale > 1)
                {
                    sr_upscale_alpha_seamless(inimage, tmpimage, waifu2x->scale);
                }
                inimage.release();
                if (ret != 0)
                {
                    v.clear_out_image();
                    v.clear_in_image();
                    v.err = sr_format_process_error(ret, gpuId);
                    v.err_code = sr_proc_error_to_code(ret);
                    sr_set_error(v.err.c_str());
                    v.isSuc = false;
                    v.update_proc_ms(start);
                    return false;
                }
                inimage = tmpimage;
            }
        }
        v.outImage.push_back(outimage.get());
        outimage.release();
    }
    v.update_proc_ms(start);
    v.clear_in_image();
    return true;
}

static bool sr_resolve_load_and_infer(Task& v, LoadThreadParams* ltp, const char* logPrefix)
{
    bool isGrayscale = false;
    if (sr_model_needs_color_detect(v.modelIndex))
    {
        isGrayscale = sr_image_is_grayscale(v);
    }
    if (!v.hasRequestedModelIndex)
    {
        v.requestedModelIndex = v.modelIndex;
        v.hasRequestedModelIndex = true;
    }
    int resolvedModelIndex = sr_resolve_model_index(v.modelIndex, v.inHeight, isGrayscale);
    if (resolvedModelIndex != v.modelIndex)
    {
        if (ltp && ltp->thread_id >= 0)
        {
            sr_printf(stdout, "[SR_VULKAN] thread:%d, auto model %s (h:%d, gray:%d) -> %s (index:%d)\n",
                ltp->thread_id, sr_get_model_name(v.modelIndex).c_str(), v.inHeight, isGrayscale ? 1 : 0,
                sr_get_model_name(resolvedModelIndex).c_str(), resolvedModelIndex);
        }
        else
        {
            sr_printf(stdout, "[SR_VULKAN] %s, auto model %s (h:%d, gray:%d) -> %s (index:%d)\n",
                logPrefix ? logPrefix : "sync", sr_get_model_name(v.modelIndex).c_str(), v.inHeight, isGrayscale ? 1 : 0,
                sr_get_model_name(resolvedModelIndex).c_str(), resolvedModelIndex);
        }
        v.modelIndex = resolvedModelIndex;
    }

    std::shared_ptr<const SuperResolution> waifu2x;
    int sts = sr_check_init_model(v.modelIndex, ltp, waifu2x);
    if (sts < 0 || !waifu2x)
    {
        v.err = sr_get_error();
        v.err_code = "model_error";
        v.isSuc = false;
        return false;
    }

    bool tta = sr_is_tta_model_index(v.modelIndex);
    return sr_run_inference(v, waifu2x.get(), tta, ltp);
}

static void sr_deliver_to_save_or_fail(Task&& v)
{
#if SR_HAS_EXCEPTIONS
    try
    {
        Tosave.put(std::move(v));
    }
    catch (...)
    {
        // Queue container allocation failed; release all task resources/reservation
        // and wake any blocked load()/load2() callers without terminating the process.
        v.clear_all();
        sr_set_error("out of memory");
        Tosave.fail_and_broadcast();
    }
#else
    Tosave.put(std::move(v));
#endif
}

static void sr_fail_task_on_handoff(Task& v, const char* errMsg, const char* errCode)
{
    if (v.fileDate)
    {
        free(v.fileDate);
        v.fileDate = NULL;
    }
    if (v.out)
    {
        free(v.out);
        v.out = NULL;
    }
    v.outSize = 0;
    v.clear_in_image();
    v.clear_out_image();
    v.inFrame.clear();
    v.iccProfile.clear();
    if (v.reservation)
        v.reservation->update_bytes(0u);
    v.isSuc = false;
#if SR_HAS_EXCEPTIONS
    try
    {
        v.err = errMsg;
        v.err_code = errCode;
        Tosave.put(std::move(v));
    }
    catch (...)
    {
        v.clear_all();
        sr_set_error(errMsg);
        Tosave.fail_and_broadcast();
    }
#else
    v.err = errMsg;
    v.err_code = errCode;
    Tosave.put(std::move(v));
#endif
}

static void* sr_decode(void* args)
{
    (void)args;
    for (;;)
    {
        Task v;
        if (Todecode.get(v) < 0 || v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }
#if SR_HAS_EXCEPTIONS
        try
        {
#endif
            if (!sr_is_valid_model_index(v.modelIndex))
            {
                if (v.fileDate)
                {
                    free(v.fileDate);
                    v.fileDate = NULL;
                }
                if (v.reservation)
                    v.reservation->update_bytes(0u);
                v.err = "invalid model index";
                v.err_code = "model_error";
                v.isSuc = false;
                sr_deliver_to_save_or_fail(std::move(v));
                continue;
            }
            v.first_frame_only = sr_format_is_single_frame(v.save_format);
            struct timespec start;
            timespec_get(&start, TIME_UTC);
            bool isSuc = false;
#if SR_HAS_EXCEPTIONS
            try
            {
                isSuc = sr_image_load(v);
            }
            catch (const std::bad_alloc&)
            {
                v.clear_in_image();
                v.inFrame.clear();
                v.err = "out of memory";
                v.err_code = "oom";
                isSuc = false;
            }
            catch (...)
            {
                v.clear_in_image();
                v.inFrame.clear();
                v.err = "internal decode error";
                v.err_code = "internal_error";
                isSuc = false;
            }
#else
            isSuc = sr_image_load(v);
#endif
            v.update_decode_ms(start);
            if (v.fileDate)
            {
                free(v.fileDate);
                v.fileDate = NULL;
            }
            if (isSuc && !v.inImage.empty() && v.inImage.front() && !v.inImage.front()->empty())
            {
                v.inWidth = v.inImage.front()->w;
                v.inHeight = v.inImage.front()->h;
                sr_trim_frames_for_single_frame_format(v);
                if (v.modelIndex < 0)
                {
                    std::string dimErr;
                    if (!sr_compute_target_dims(v.inImage.front()->w, v.inImage.front()->h, v.scale, v.toW, v.toH, dimErr))
                    {
                        v.clear_in_image();
                        if (v.reservation)
                            v.reservation->update_bytes(0u);
                        v.err = dimErr;
                        v.err_code = "invalid_arg";
                        v.isSuc = false;
                        sr_deliver_to_save_or_fail(std::move(v));
                    }
                    else
                    {
                        v.outImage = std::move(v.inImage);
                        v.inImage.clear();
                        Toencode.put(std::move(v));
                    }
                }
                else
                {
                    Toproc.put(std::move(v));
                }
            }
            else
            {
                v.clear_in_image();
                if (v.reservation)
                    v.reservation->update_bytes(0u);
                if (v.err.empty())
                    v.err = "decode picture error";
                if (v.err_code.empty() || v.err_code == "ok")
                    v.err_code = "io_error";
                v.isSuc = false;
                sr_deliver_to_save_or_fail(std::move(v));
            }
#if SR_HAS_EXCEPTIONS
        }
        catch (const std::bad_alloc&)
        {
            sr_fail_task_on_handoff(v, "out of memory", "oom");
        }
        catch (...)
        {
            sr_fail_task_on_handoff(v, "internal decode error", "internal_error");
        }
#endif
    }
    return NULL;
}

static void* sr_encode(void* args)
{
    (void)args;
    for (;;)
    {
        Task v;
        if (Toencode.get(v) < 0 || v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }

#if SR_HAS_EXCEPTIONS
        try
        {
#endif
            struct timespec start;
            timespec_get(&start, TIME_UTC);
            bool isSuc = false;
#if SR_HAS_EXCEPTIONS
            try
            {
                isSuc = sr_image_save(v);
            }
            catch (const std::bad_alloc&)
            {
                if (v.out)
                {
                    free(v.out);
                    v.out = NULL;
                }
                v.outSize = 0;
                v.err = "out of memory";
                v.err_code = "oom";
                isSuc = false;
            }
            catch (...)
            {
                if (v.out)
                {
                    free(v.out);
                    v.out = NULL;
                }
                v.outSize = 0;
                v.err = "internal encode error";
                v.err_code = "internal_error";
                isSuc = false;
            }
#else
            isSuc = sr_image_save(v);
#endif
            if (isSuc && !v.outImage.empty() && v.outImage.front())
            {
                v.outWidth = v.outImage.front()->w;
                v.outHeight = v.outImage.front()->h;
            }
            v.clear_out_image();
            v.update_encode_ms(start);
            v.update_all_ms();
            sr_printf(stdout, "[SR_VULKAN] end encode imageId :%d, decode:%.2fs, proc:%.2fs, encode:%.2fs, \n",
                v.callBack, v.decode_tick, v.proc_tick, v.encode_tick);

            if (v.reservation)
                v.reservation->update_bytes(isSuc ? static_cast<size_t>(std::max(0, v.outSize)) : 0u);

            if (isSuc)
            {
                sr_deliver_to_save_or_fail(std::move(v));
            }
            else
            {
                if (v.err.empty())
                    v.err = "encode picture error";
                if (v.err_code.empty() || v.err_code == "ok")
                    v.err_code = "io_error";
                v.isSuc = false;
                sr_deliver_to_save_or_fail(std::move(v));
            }
#if SR_HAS_EXCEPTIONS
        }
        catch (const std::bad_alloc&)
        {
            sr_fail_task_on_handoff(v, "out of memory", "oom");
        }
        catch (...)
        {
            sr_fail_task_on_handoff(v, "internal encode error", "internal_error");
        }
#endif
    }
    return NULL;
}

static void* sr_proc(void* args)
{
    std::unique_ptr<LoadThreadParams> ltp(static_cast<LoadThreadParams*>(args));
    for (;;)
    {
        Task v;
        if (Toproc.get(v) < 0 || v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }
#if SR_HAS_EXCEPTIONS
        try
        {
#endif
            bool inferOk = false;
#if SR_HAS_EXCEPTIONS
            try
            {
                inferOk = sr_resolve_load_and_infer(v, ltp.get(), "async");
            }
            catch (const std::bad_alloc&)
            {
                v.clear_out_image();
                v.clear_in_image();
                v.err = "out of memory";
                v.err_code = "oom";
                v.isSuc = false;
                inferOk = false;
            }
            catch (...)
            {
                v.clear_out_image();
                v.clear_in_image();
                v.err = "internal inference error";
                v.err_code = "internal_error";
                v.isSuc = false;
                inferOk = false;
            }
#else
            inferOk = sr_resolve_load_and_infer(v, ltp.get(), "async");
#endif
            if (!inferOk)
            {
                if (v.reservation)
                    v.reservation->update_bytes(0u);
                sr_deliver_to_save_or_fail(std::move(v));
                continue;
            }
            Toencode.put(std::move(v));
#if SR_HAS_EXCEPTIONS
        }
        catch (const std::bad_alloc&)
        {
            sr_fail_task_on_handoff(v, "out of memory", "oom");
        }
        catch (...)
        {
            sr_fail_task_on_handoff(v, "internal inference error", "internal_error");
        }
#endif
    }
    return NULL;
}

void sr_pipeline_clear_queues()
{
    Toencode.clear();
    Toproc.clear();
    Todecode.clear();
    Tosave.clear();
}

void sr_pipeline_start(int decodeJobs, int procJobs, int encodeJobs)
{
    Todecode.reset_fatal();
    Toproc.reset_fatal();
    Toencode.reset_fatal();
    Tosave.reset_fatal();
    ProcThreads.resize(procJobs);
    for (int j = 0; j < decodeJobs; j++)
    {
        ncnn::Thread* decode_thread = new ncnn::Thread(sr_decode);
        OtherThreads.push_back(decode_thread);
    }
    for (int j = 0; j < encodeJobs; j++)
    {
        ncnn::Thread* encode_thread = new ncnn::Thread(sr_encode);
        OtherThreads.push_back(encode_thread);
    }

    int total_jobs_proc_id = 0;
    for (int j = 0; j < procJobs; j++)
    {
        LoadThreadParams* ltp = new LoadThreadParams();
        ltp->thread_id = j + 1;
        ProcThreads[total_jobs_proc_id++] = new ncnn::Thread(sr_proc, (void*)ltp);
    }
}

void sr_pipeline_signal_stop(int decodeJobs, int encodeJobs)
{
    sr_pipeline_clear_queues();
    Task end;
    end.id = -233;
    for (int i = 0; i < decodeJobs; i++)
    {
        Todecode.put(end);
    }
    for (size_t i = 0; i < ProcThreads.size(); i++)
    {
        Toproc.put(end);
    }
    for (int i = 0; i < encodeJobs; i++)
    {
        Toencode.put(end);
    }

    Toproc.broadcast();
    Tosave.broadcast();
    Toencode.broadcast();
    Todecode.broadcast();
}

void sr_pipeline_join_and_clear()
{
    for (size_t i = 0; i < OtherThreads.size(); i++)
    {
        if (OtherThreads[i])
        {
            OtherThreads[i]->join();
            delete OtherThreads[i];
        }
    }
    OtherThreads.clear();

    for (size_t i = 0; i < ProcThreads.size(); i++)
    {
        if (ProcThreads[i])
        {
            ProcThreads[i]->join();
            delete ProcThreads[i];
        }
    }
    ProcThreads.clear();
}

int sr_getData2(SrTaskResult& result, unsigned int timeout)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if (sr_is_sync_only_mode())
    {
        sr_set_error("async queue threads disabled");
        return -1;
    }
    Task v;

    int qrc = Tosave.get(v, timeout);
    if (qrc == 0)
    {
        return 0;
    }
    if (qrc < 0 || v.id == 0 || v.id == -233)
    {
        sr_set_error(Tosave.has_fatal_error() ? "out of memory" : "sr_vulkan already stop");
        return -1;
    }
    sr_fill_task_result(v, result, false);
    return v.id;
}

int sr_getData(void*& out, unsigned long& outSize, double& tick, int& callBack, char* format, unsigned int timeout)
{
    SrTaskResult result;
    int sts = sr_getData2(result, timeout);
    if (sts <= 0)
    {
        return sts;
    }
    callBack = result.callBack;
    if (!result.isSuc)
    {
        return sts;
    }
    out = result.out;
    outSize = static_cast<unsigned long>(result.outSize);
    snprintf(format, 16, "%s", result.format.c_str());
    tick = result.tick;
    return sts;
}

int sr_addData(const unsigned char* data, unsigned int size, int callBack, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize, int qualityOverride)
{
    struct RawDataGuard
    {
        void* ptr;
        explicit RawDataGuard(void* p) : ptr(p) {}
        ~RawDataGuard()
        {
            if (ptr)
            {
                free(ptr);
                ptr = NULL;
            }
        }
        void release() { ptr = NULL; }
    } dataGuard((void*)data);

    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if (sr_is_sync_only_mode())
    {
        sr_set_error("async queue threads disabled");
        return -1;
    }
    if (!sr_is_valid_quality_override(qualityOverride))
    {
        sr_set_error("quality must be in range 1..100");
        return -1;
    }
    Task v;
    int nextId = 0;
    do
    {
        unsigned int raw = static_cast<unsigned int>(AutoTaskId.fetch_add(1)) + 1u;
        nextId = static_cast<int>(raw & 0x7fffffffu);
    } while (nextId <= 0 || nextId == -233);
    v.id = nextId;
    v.fileDate = (void*)data;
    v.fileSize = size;
    v.callBack = callBack;
    v.modelIndex = modelIndex;
    v.requestedModelIndex = modelIndex;
    v.hasRequestedModelIndex = true;
    v.toH = toH;
    v.toW = toW;
    v.scale = scale;
    v.tileSize = tileSize;
    sr_apply_task_quality(v, qualityOverride);
    v.avif_speed = sr_get_global_avif_speed();
    v.auto_transfom = sr_get_global_auto_transform();
    if ((toH <= 0 || toW <= 0) && (!std::isfinite(scale) || scale <= 0.0f))
    {
        v.fileDate = NULL;
        sr_set_error("invalid scale params");
        return -1;
    }

    if (format) v.save_format = format;

    sr_ascii_tolower(v.save_format);
    if (sr_is_valid_save_format(v.save_format))
    {
        std::shared_ptr<SrQueueReservation> reservation = sr_queue_try_reserve(static_cast<size_t>(size));
        if (!reservation)
        {
            v.fileDate = NULL;
            sr_set_error("async queue limit exceeded");
            return -4;
        }
        v.reservation = std::move(reservation);
        int taskId = v.id;
        Todecode.put(std::move(v));
        dataGuard.release();
        return taskId;
    }

    v.fileDate = NULL;
    if (sr_format_is_known_unsupported_save(v.save_format))
    {
        std::string errMsg = (v.save_format == "avif")
            ? "avif encoding is not enabled"
            : (v.save_format + " encoding is not supported");
        sr_set_error(errMsg.c_str());
    }
    else
    {
        sr_set_error("invalid picture format");
    }
    return -1;
}

int sr_process(const unsigned char* data, unsigned int size, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize, SrTaskResult& result, int qualityOverride)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if ((toH <= 0 || toW <= 0) && (!std::isfinite(scale) || scale <= 0.0f))
    {
        sr_set_error("invalid scale params");
        return -1;
    }
    if (!sr_is_valid_quality_override(qualityOverride))
    {
        Task errTask;
        errTask.modelIndex = modelIndex;
        errTask.isSuc = false;
        errTask.err = "quality must be in range 1..100";
        errTask.err_code = "invalid_arg";
        sr_fill_task_result(errTask, result, true);
        return 1;
    }

    std::string saveFormat;
    if (format)
        saveFormat = format;
    sr_ascii_tolower(saveFormat);
    if (!sr_is_valid_save_format(saveFormat))
    {
        Task errTask;
        errTask.modelIndex = modelIndex;
        errTask.isSuc = false;
        if (sr_format_is_known_unsupported_save(saveFormat))
        {
            errTask.err = (saveFormat == "avif") ? "avif encoding is not enabled" : (saveFormat + " encoding is not supported");
            errTask.err_code = "unsupported";
        }
        else
        {
            errTask.err = "invalid picture format";
            errTask.err_code = "invalid_arg";
        }
        sr_fill_task_result(errTask, result, true);
        return 1;
    }

    Task v;
    v.id = 1;
    v.fileDate = const_cast<unsigned char*>(data);
    v.fileSize = static_cast<int>(size);
    v.callBack = 0;
    v.modelIndex = modelIndex;
    v.toH = toH;
    v.toW = toW;
    v.scale = scale;
    v.tileSize = tileSize;
    sr_apply_task_quality(v, qualityOverride);
    v.avif_speed = sr_get_global_avif_speed();
    v.auto_transfom = sr_get_global_auto_transform();
    v.save_format = saveFormat;
    v.first_frame_only = sr_format_is_single_frame(saveFormat);

    if (!sr_is_valid_model_index(v.modelIndex))
    {
        v.err = "invalid model index";
        v.err_code = "model_error";
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }

    struct timespec decodeStart;
    timespec_get(&decodeStart, TIME_UTC);
    bool isSuc = sr_image_load(v);
    v.update_decode_ms(decodeStart);
    v.fileDate = NULL;

    if (!isSuc || v.inImage.empty() || !v.inImage.front() || v.inImage.front()->empty())
    {
        v.clear_in_image();
        if (v.err.empty())
            v.err = "decode picture error";
        if (v.err_code.empty() || v.err_code == "ok")
            v.err_code = "io_error";
        v.isSuc = false;
        v.update_all_ms();
        sr_fill_task_result(v, result, true);
        return 1;
    }

    v.inWidth = v.inImage.front()->w;
    v.inHeight = v.inImage.front()->h;
    sr_trim_frames_for_single_frame_format(v);

    if (v.modelIndex < 0)
    {
        std::string dimErr;
        if (!sr_compute_target_dims(v.inImage.front()->w, v.inImage.front()->h, v.scale, v.toW, v.toH, dimErr))
        {
            v.clear_in_image();
            v.err = dimErr;
            v.err_code = "invalid_arg";
            v.isSuc = false;
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }
        v.outImage = v.inImage;
        v.inImage.clear();
    }
    else
    {
        LoadThreadParams syncLtp;
        syncLtp.thread_id = -1;
        if (!sr_resolve_load_and_infer(v, &syncLtp, "sync"))
        {
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }
    }

    struct timespec encodeStart;
    timespec_get(&encodeStart, TIME_UTC);
    bool saveSuc = sr_image_save(v);
    if (saveSuc && !v.outImage.empty() && v.outImage.front())
    {
        v.outWidth = v.outImage.front()->w;
        v.outHeight = v.outImage.front()->h;
    }
    v.clear_out_image();
    v.update_encode_ms(encodeStart);
    v.update_all_ms();

    if (!saveSuc)
    {
        if (v.err.empty())
            v.err = "encode picture error";
        if (v.err_code.empty() || v.err_code == "ok")
            v.err_code = "io_error";
        v.isSuc = false;
    }
    sr_fill_task_result(v, result, true);
    return 1;
}

int sr_process_raw(const unsigned char* data, size_t size, int width, int height, int channels, int bitDepth, int modelIndex, unsigned long toW, unsigned long toH, float scale, int tileSize, SrTaskResult& result)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if (!data || width <= 0 || height <= 0)
    {
        sr_set_error("invalid raw image dimensions");
        return -1;
    }
    {
        std::string dimErr, dimCode;
        if (!sr_check_decode_dims(static_cast<uint64_t>(width), static_cast<uint64_t>(height), dimErr, dimCode))
        {
            sr_set_error(dimErr.c_str());
            return -1;
        }
    }
    if (channels != 3 && channels != 4)
    {
        sr_set_error("channels must be 3 or 4");
        return -1;
    }
    if (bitDepth != 8 && bitDepth != 16)
    {
        sr_set_error("bitDepth must be 8 or 16");
        return -1;
    }
    if ((toH <= 0 || toW <= 0) && (!std::isfinite(scale) || scale <= 0.0f))
    {
        sr_set_error("invalid scale params");
        return -1;
    }

    const size_t bytesPerSample = (bitDepth == 16) ? 2u : 1u;
    const size_t bytesPerPixel = static_cast<size_t>(channels) * bytesPerSample;
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (static_cast<size_t>(height) > SIZE_MAX / static_cast<size_t>(width) ||
        pixels > SIZE_MAX / bytesPerPixel)
    {
        sr_set_error("raw image size overflow");
        return -1;
    }
    const size_t expectedSize = pixels * bytesPerPixel;
    if (size != expectedSize)
    {
        sr_set_error("raw buffer size mismatch");
        return -1;
    }

    Task v;
    v.id = 1;
    v.callBack = 0;
    v.load_format = "raw";
    v.save_format = "raw";
    v.inWidth = width;
    v.inHeight = height;
    v.bitDepth = bitDepth;
    v.isAnimated = false;
    v.modelIndex = modelIndex;
    v.toH = toH;
    v.toW = toW;
    v.scale = scale;
    v.tileSize = tileSize;

    if (!sr_is_valid_model_index(v.modelIndex))
    {
        v.err = "invalid model index";
        v.err_code = "model_error";
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }

    ncnn::Mat* inMat = new ncnn::Mat();
    inMat->create(width, height, bytesPerPixel, channels);
    if (inMat->empty())
    {
        delete inMat;
        v.err = "out of memory allocating raw input";
        v.err_code = "oom";
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }
    std::memcpy(inMat->data, data, expectedSize);
    v.inImage.push_back(inMat);

    if (v.modelIndex < 0)
    {
        std::string dimErr;
        if (!sr_compute_target_dims(width, height, v.scale, v.toW, v.toH, dimErr))
        {
            v.clear_in_image();
            v.err = dimErr;
            v.err_code = "invalid_arg";
            v.isSuc = false;
            sr_fill_task_result(v, result, true);
            return 1;
        }
        v.outImage = v.inImage;
        v.inImage.clear();
    }
    else
    {
        LoadThreadParams syncLtp;
        syncLtp.thread_id = -1;
        if (!sr_resolve_load_and_infer(v, &syncLtp, "sync raw"))
        {
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }
    }

    struct timespec encodeStart;
    timespec_get(&encodeStart, TIME_UTC);
    if (!sr_image_resize(v))
    {
        v.clear_out_image();
        v.update_encode_ms(encodeStart);
        v.update_all_ms();
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }

    void* outBuf = NULL;
    size_t outBytes = 0;
    int outChannels = 0;
    bool ok = false;
    if (!v.outImage.empty() && v.outImage.front() && !v.outImage.front()->empty())
    {
        ncnn::Mat* outMat = v.outImage.front();
        size_t outPixels = static_cast<size_t>(outMat->w) * static_cast<size_t>(outMat->h);
        if (static_cast<size_t>(outMat->h) <= SIZE_MAX / static_cast<size_t>(outMat->w) &&
            outPixels <= SIZE_MAX / outMat->elemsize)
        {
            outBytes = outPixels * outMat->elemsize;
            outBuf = malloc(outBytes);
            if (outBuf)
            {
                std::memcpy(outBuf, outMat->data, outBytes);
                v.outWidth = outMat->w;
                v.outHeight = outMat->h;
                outChannels = outMat->elempack;
                ok = true;
            }
            else
            {
                v.err = "out of memory allocating raw output";
                v.err_code = "oom";
            }
        }
        else
        {
            v.err = "raw output size overflow";
            v.err_code = "oom";
        }
    }
    else
    {
        v.err = "raw inference produced empty output";
        v.err_code = "model_error";
    }

    v.clear_out_image();
    v.update_encode_ms(encodeStart);
    v.update_all_ms();

    if (!ok)
    {
        if (outBuf)
            free(outBuf);
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }

    sr_fill_task_result(v, result, true);
    result.out = outBuf;
    result.outSize = outBytes;
    result.channels = outChannels;
    return 1;
}

int sr_clear()
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        return 0;
    }
    sr_pipeline_clear_queues();
    return 0;
}

int sr_remove_wait(std::set<int>& taskIds)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
        return 0;
    Todecode.remove(taskIds);
    Toproc.remove(taskIds);
    return 0;
}

int sr_remove(std::set<int>& taskIds)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
        return 0;
    Toencode.remove(taskIds);
    Toproc.remove(taskIds);
    Todecode.remove(taskIds);
    Tosave.remove(taskIds);
    return 0;
}
