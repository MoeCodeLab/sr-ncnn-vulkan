#include "sr_pipeline.h"
#include "sr_internal.h"
#include "sr_codec.h"
#include "sr_model.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>

static TaskQueue Todecode;
static TaskQueue Toproc;
static TaskQueue Toencode;
static TaskQueue Tosave;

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
        sr_printf(stdout, "[SR_VULKAN] start encode thread: %d, imageId :%d, gpu:%s, format:%s, model:%s, noise:%d, scale:%d, to_size:%d_%d, tta:%d, tileSize:%d, to_tile:%d\n",
            thread_id, v.callBack, name, v.save_format.c_str(), waifu2x->mode_name.c_str(), waifu2x->noise, waifu2x->scale, v.toW, v.toH, tta_mode, waifu2x->tilesize, v.tileSize);
    }

    int scale_run_count = 1;
    int frame = 0;
    for (std::list<ncnn::Mat*>::iterator in = v.inImage.begin(); in != v.inImage.end(); in++)
    {
        frame++;
        ncnn::Mat& inimage = **in;
        if (in == v.inImage.begin())
        {
            if (v.toH <= 0 || v.toW <= 0)
            {
                v.toH = static_cast<unsigned long>(ceil(v.scale * inimage.h));
                v.toW = static_cast<unsigned long>(ceil(v.scale * inimage.w));
            }

            scale_run_count = 1;

            if (waifu2x->scale <= 1)
            {
                scale_run_count = 1;
            }
            else if (v.toH > 0 && v.toW > 0 && inimage.h > 0 && inimage.w > 0)
            {
                scale_run_count = std::max(int(ceil(v.toW * 1.0 / inimage.w)), scale_run_count);
                scale_run_count = std::max(int(ceil(v.toH * 1.0 / inimage.h)), scale_run_count);
                scale_run_count = static_cast<int>(ceil(log(scale_run_count) / log(waifu2x->scale)));
                scale_run_count = std::max(scale_run_count, 1);
            }
        }
        int toW = static_cast<int>(inimage.w * pow(waifu2x->scale, scale_run_count));
        int toH = static_cast<int>(inimage.h * pow(waifu2x->scale, scale_run_count));
        ncnn::Mat* outimage = new ncnn::Mat(toW, toH, (size_t)inimage.elemsize, inimage.elempack);
        if (outimage->empty())
        {
            delete outimage;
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
                inimage.release();
                if (ret != 0)
                {
                    delete outimage;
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
                    delete outimage;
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
                inimage.release();
                if (ret != 0)
                {
                    delete outimage;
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
        v.outImage.push_back(outimage);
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

static void* sr_decode(void* args)
{
    (void)args;
    for (;;)
    {
        Task v;
        Todecode.get(v);
        if (v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }
        if (!sr_is_valid_model_index(v.modelIndex))
        {
            if (v.fileDate)
            {
                free(v.fileDate);
                v.fileDate = NULL;
            }
            v.err = "invalid model index";
            v.err_code = "model_error";
            v.isSuc = false;
            Tosave.put(v);
            continue;
        }
        struct timespec start;
        timespec_get(&start, TIME_UTC);
        bool isSuc = sr_image_load(v);
        v.update_decode_ms(start);
        if (v.fileDate)
        {
            free(v.fileDate);
            v.fileDate = NULL;
        }
        if (isSuc)
        {
            if (!v.inImage.empty() && v.inImage.front())
            {
                v.inWidth = v.inImage.front()->w;
                v.inHeight = v.inImage.front()->h;
                v.isAnimated = (v.inImage.size() > 1);
            }
            if (v.modelIndex < 0 && !v.inImage.empty())
            {
                if (v.toH <= 0 || v.toW <= 0)
                {
                    v.toW = static_cast<unsigned long>(ceil(v.scale * v.inImage.front()->w));
                    v.toH = static_cast<unsigned long>(ceil(v.scale * v.inImage.front()->h));
                }
                v.outImage = v.inImage;
                v.inImage.clear();
                Toencode.put(v);
            }
            else
            {
                Toproc.put(v);
            }
        }
        else
        {
            if (v.err.empty())
                v.err = "decode pictrue error";
            v.err_code = "io_error";
            v.isSuc = false;
            Tosave.put(v);
        }
    }
    return NULL;
}

static void* sr_encode(void* args)
{
    (void)args;
    for (;;)
    {
        Task v;
        Toencode.get(v);
        if (v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }

        struct timespec start;
        timespec_get(&start, TIME_UTC);
        bool isSuc = sr_image_save(v);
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

        if (isSuc)
        {
            Tosave.put(v);
        }
        else
        {
            const char* err = sr_image_last_error();
            if (err && v.err.empty())
            {
                v.err = err;
            }
            v.err_code = "io_error";
            v.isSuc = false;
            Tosave.put(v);
        }
    }
    return NULL;
}

static void* sr_proc(void* args)
{
    LoadThreadParams* ltp = (LoadThreadParams*)args;
    for (;;)
    {
        Task v;
        Toproc.get(v);
        if (v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }
        if (!sr_resolve_load_and_infer(v, ltp, "async"))
        {
            Tosave.put(v);
            continue;
        }
        Toencode.put(v);
    }
    delete ltp;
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
    Task v;

    Tosave.get(v, timeout);
    if (v.id == 0)
    {
        sr_set_error("sr_vulkan already stop");
        return -1;
    }

    if (v.id == -233)
    {
        sr_set_error("sr_vulkan already stop");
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

int sr_addData(const unsigned char* data, unsigned int size, int callBack, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        if (data)
            free((void*)data);
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if (sr_is_sync_only_mode())
    {
        if (data)
            free((void*)data);
        sr_set_error("async queue threads disabled");
        return -1;
    }
    Task v;
    AutoTaskId++;
    v.id = AutoTaskId;
    v.fileDate = (void*)data;
    v.fileSize = size;
    v.callBack = callBack;
    v.modelIndex = modelIndex;
    v.toH = toH;
    v.toW = toW;
    v.scale = scale;
    v.tileSize = tileSize;
    v.webp_quality = sr_get_global_webp_quality();
    v.auto_transfom = sr_get_global_auto_transform();
    if ((toH <= 0 || toW <= 0) && scale <= 0)
    {
        if (v.fileDate)
        {
            free(v.fileDate);
            v.fileDate = NULL;
        }
        sr_set_error("invalid scale params");
        return -1;
    }

    if (format) v.save_format = format;

    std::transform(v.save_format.begin(), v.save_format.end(), v.save_format.begin(), ::tolower);
    if (sr_is_valid_save_format(v.save_format))
    {
        Todecode.put(v);
        return v.id;
    }

    if (v.fileDate)
    {
        free(v.fileDate);
        v.fileDate = NULL;
    }
    sr_set_error("invalid pictrue format");
    return -1;
}

int sr_process(const unsigned char* data, unsigned int size, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize, SrTaskResult& result)
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        sr_set_error("sr_vulkan not init");
        return -1;
    }
    if ((toH <= 0 || toW <= 0) && scale <= 0)
    {
        sr_set_error("invalid scale params");
        return -1;
    }

    std::string saveFormat;
    if (format)
        saveFormat = format;
    std::transform(saveFormat.begin(), saveFormat.end(), saveFormat.begin(), ::tolower);
    if (!sr_is_valid_save_format(saveFormat))
    {
        sr_set_error("invalid pictrue format");
        return -1;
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
    v.webp_quality = sr_get_global_webp_quality();
    v.auto_transfom = sr_get_global_auto_transform();
    v.save_format = saveFormat;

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

    if (!isSuc)
    {
        if (v.err.empty())
            v.err = "decode pictrue error";
        v.err_code = "io_error";
        v.isSuc = false;
        v.update_all_ms();
        sr_fill_task_result(v, result, true);
        return 1;
    }

    if (!v.inImage.empty() && v.inImage.front())
    {
        v.inWidth = v.inImage.front()->w;
        v.inHeight = v.inImage.front()->h;
        v.isAnimated = (v.inImage.size() > 1);
    }

    if (v.modelIndex < 0 && !v.inImage.empty())
    {
        if (v.toH <= 0 || v.toW <= 0)
        {
            v.toW = static_cast<unsigned long>(ceil(v.scale * v.inImage.front()->w));
            v.toH = static_cast<unsigned long>(ceil(v.scale * v.inImage.front()->h));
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
        const char* err = sr_image_last_error();
        if (err && v.err.empty())
            v.err = err;
        if (v.err.empty())
            v.err = "encode pictrue error";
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
    if ((toH <= 0 || toW <= 0) && scale <= 0)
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
        if (v.toH <= 0 || v.toW <= 0)
        {
            v.toW = static_cast<unsigned long>(ceil(v.scale * width));
            v.toH = static_cast<unsigned long>(ceil(v.scale * height));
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
    sr_image_resize(v);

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
