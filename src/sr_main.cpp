#include "sr_main.h"
#include "other_image.h"

//#endif // _WIN32

#include <cmath>
#include <cctype>
#include <atomic>
#include <csignal>
#include <thread>

std::atomic<bool> IsExitFlag(false);

static std::mutex g_mutex;
static std::mutex g_load_model;
static std::mutex g_lifecycle_mutex;
static std::condition_variable g_lifecycle_cv;
static SrLifecycleState g_lifecycle_state = SrLifecycleState::UNINIT;
static bool g_lifecycle_transitioning = false;
static int g_active_sync_calls = 0;
static bool g_gpu_instance_created = false;
static bool g_sync_only_mode = false;

static std::string ErrMsg;
static std::vector<ncnn::Thread*> ProcThreads;
static std::vector<ncnn::Thread*> OtherThreads;

struct SrLifecycleCallGuard
{
    bool acquired = false;

    explicit SrLifecycleCallGuard(bool requireReady)
    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        bool ok = requireReady
            ? (g_lifecycle_state == SrLifecycleState::READY && !g_lifecycle_transitioning)
            : ((g_lifecycle_state == SrLifecycleState::INITED || g_lifecycle_state == SrLifecycleState::READY) && !g_lifecycle_transitioning);
        if (ok)
        {
            ++g_active_sync_calls;
            acquired = true;
        }
    }

    ~SrLifecycleCallGuard()
    {
        if (acquired)
        {
            std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
            --g_active_sync_calls;
            if (g_active_sync_calls == 0)
            {
                g_lifecycle_cv.notify_all();
            }
        }
    }

    SrLifecycleCallGuard(const SrLifecycleCallGuard&) = delete;
    SrLifecycleCallGuard& operator=(const SrLifecycleCallGuard&) = delete;
};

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

static TaskQueue Todecode;
static TaskQueue Toproc;
static TaskQueue Toencode;
static TaskQueue Tosave;

static const size_t DEFAULT_MAX_SHARED_MODELS = 6;
static size_t MaxSharedModels = DEFAULT_MAX_SHARED_MODELS;
struct SharedModelEntry
{
    std::shared_ptr<const SuperResolution> model;
    std::list<int>::iterator lruIt;
};
static std::map<int, SharedModelEntry> SharedModels;
static std::list<int> SharedModelsLru;

static std::vector<SrModelInfo> RegisteredModels;
static bool BuiltinModelsInitialized = false;

static inline int sr_model_key_to_index(int modelKey)
{
    return modelKey * 2 + 1;
}

static inline int sr_model_index_to_key(int modelIndex)
{
    if (modelIndex < 1)
        return -1;
    return (modelIndex - 1) / 2;
}

static inline bool sr_is_tta_model_index(int modelIndex)
{
    return modelIndex >= 1 && ((modelIndex - 1) % 2 == 1);
}

static void ensure_builtin_models_registered_locked();
static bool sr_model_needs_color_detect(int initModel);
static bool sr_is_grayscale_image(const Task& v);

#if _WIN32
static std::wstring utf8_to_wstring(const std::string& str)
{
    if (str.empty())
        return std::wstring();
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), NULL, 0);
    if (len <= 0)
        return std::wstring(str.begin(), str.end());
    std::wstring wstr(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), &wstr[0], len);
    return wstr;
}
#endif

static void evict_shared_models_to_limit(size_t limit)
{
    while (SharedModels.size() > limit && !SharedModelsLru.empty())
    {
        int oldestKey = SharedModelsLru.back();
        SharedModelsLru.pop_back();
        auto it = SharedModels.find(oldestKey);
        if (it != SharedModels.end())
        {
            sr_printf(stdout, "[SR_VULKAN] evict model %s, index:%d\n", it->second.model->mode_name.c_str(), oldestKey);
            SharedModels.erase(it);
        }
    }
}

static void evict_shared_models_for_insert()
{
    size_t target = (MaxSharedModels > 0) ? (MaxSharedModels - 1) : 0;
    evict_shared_models_to_limit(target);
}

static void insert_shared_model(int modelKey, const std::shared_ptr<const SuperResolution>& model)
{
    auto existing = SharedModels.find(modelKey);
    if (existing != SharedModels.end())
    {
        SharedModelsLru.erase(existing->second.lruIt);
        SharedModels.erase(existing);
    }
    if (MaxSharedModels == 0)
    {
        evict_shared_models_to_limit(0);
        return;
    }
    evict_shared_models_for_insert();
    SharedModelsLru.push_front(modelKey);
    SharedModelEntry entry;
    entry.model = model;
    entry.lruIt = SharedModelsLru.begin();
    SharedModels[modelKey] = entry;
}

static void clear_shared_models_locked()
{
    SharedModels.clear();
    SharedModelsLru.clear();
}

static void clear_shared_models()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    clear_shared_models_locked();
}


static int GpuId = 0;
static int TotalJobsProc = 0;
static int TotalJobsDecode = 0;
static int TotalJobsEncode = 0;
static int NumThreads = 1;          // cpu threads
static std::atomic<int> AutoTaskId(1);

static std::atomic<int> GlobalWebpQuality(100);
static int RealcuganSyncgap = 1;
static std::atomic<bool> GlobalAutoTransform(true);

static std::atomic<bool> IsDebug(false);

SrChar GlobalModelPath[1024] = {0};
SrChar DefaultModelPath[1024] = {0};

static size_t sr_get_path_size_locked()
{
#if _WIN32
    return wcslen(GlobalModelPath);
#else
    return strlen(GlobalModelPath);
#endif
}

static void sr_clear_queues_internal()
{
    Toencode.clear();
    Toproc.clear();
    Todecode.clear();
    Tosave.clear();
}

static void sr_finalize_stop()
{
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() { return g_active_sync_calls == 0; });
    }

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

    {
        std::lock_guard<std::mutex> lock(g_load_model);
        clear_shared_models_locked();
        RegisteredModels.erase(
            std::remove_if(
                RegisteredModels.begin(),
                RegisteredModels.end(),
                [](const SrModelInfo& info) { return !info.isBuiltin; }),
            RegisteredModels.end());
    }

    sr_clear_queues_internal();
    TotalJobsDecode = 0;
    TotalJobsProc = 0;
    TotalJobsEncode = 0;
    g_sync_only_mode = false;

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



static bool sr_is_valid_save_format(const std::string& fmt)
{
    return fmt.empty() || !fmt.compare("jpg") || !fmt.compare("jpeg") ||
        !fmt.compare("png") || !fmt.compare("webp") ||
        !fmt.compare("bmp") || !fmt.compare("apng") || !fmt.compare("jxl");
}

static void sr_fill_task_result(Task& v, SrTaskResult& result, bool preserve_file_data = false)
{
    result.callBack = v.callBack;
    result.inFormat = v.load_format;
    result.inWidth = v.inWidth;
    result.inHeight = v.inHeight;
    result.outWidth = v.outWidth;
    result.outHeight = v.outHeight;
    result.modelIndex = v.modelIndex;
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

    if (!v.isSuc) {
        if (v.out) {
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

int sr_getData(void*& out, unsigned long& outSize, double& tick, int& callBack, char * format, unsigned int timeout = 10)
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

static bool is_valid_model_index(int modelIndex)
{
    if (modelIndex < 0)
        return true;
    int modelKey = sr_model_index_to_key(modelIndex);
    if (modelKey < 0)
        return false;
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    return modelKey < static_cast<int>(RegisteredModels.size()) && !RegisteredModels[modelKey].isRemoved;
}

void* sr_decode(void* args)
{
    for (;;)
    {
        Task v;
        Todecode.get(v);
        if (v.id == -233 || IsExitFlag)
        {
            v.clear_all();
            break;
        }
        if (!is_valid_model_index(v.modelIndex))
        {
            if (v.fileDate) {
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
        bool isSuc = to_load(v);
        v.update_decode_ms(start);
        if (v.fileDate) {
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
            if (v.modelIndex < 0 && !v.inImage.empty()) {
                if (v.toH <= 0 || v.toW <= 0)
                {
                    v.toW = ceil(v.scale * v.inImage.front()->w);
                    v.toH = ceil(v.scale * v.inImage.front()->h);
                }
                v.outImage = v.inImage;
                v.inImage.clear();
                Toencode.put(v);
            }
            else {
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
void* sr_encode(void* args)
{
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
        bool isSuc = to_save(v);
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
            const char* err = stbi_failure_reason();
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
static bool sr_run_inference(Task &v, const SuperResolution* waifu2x, bool tta_mode, LoadThreadParams* ltp)
{
    struct timespec start;
    timespec_get(&start, TIME_UTC);

    const char* name;
    if (GpuId >= 0)
        name = ncnn::get_gpu_info(GpuId).device_name();
    else
        name = "cpu";

    int thread_id = ltp ? ltp->thread_id : -1;
    if (v.toH <= 0 || v.toW <= 0)
    {
        sr_printf(stdout, "[SR_VULKAN] start encode thread: %d, imageId :%d, gpu:%s, format:%s, model:%s, noise:%d, scale:%d, to_scale:%.2f, tta:%d, tileSize:%d, to_tile:%d\n",
            thread_id, v.callBack, name, v.save_format.c_str(), waifu2x->mode_name.c_str(), waifu2x->noise, waifu2x->scale, v.scale, tta_mode, waifu2x->tilesize, v.tileSize);
    }
    else {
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
                v.toH = ceil(v.scale * inimage.h);
                v.toW = ceil(v.scale * inimage.w);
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
                scale_run_count = ceil(log(scale_run_count) / log(waifu2x->scale));
                scale_run_count = std::max(scale_run_count, 1);
            }
        }
        int toW = inimage.w * pow(waifu2x->scale, scale_run_count);
        int toH = inimage.h * pow(waifu2x->scale, scale_run_count);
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
                    v.err = sr_format_process_error(ret, GpuId);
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
                    v.err = sr_format_process_error(ret, GpuId);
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

void* sr_process_data(Task &v, const SuperResolution* waifu2x, bool tta_mode, LoadThreadParams* ltp)
{
    if (!sr_run_inference(v, waifu2x, tta_mode, ltp))
    {
        Tosave.put(v);
        return NULL;
    }
    Toencode.put(v);
    return NULL;
}

void* sr_proc(void* args)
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
        bool isGrayscale = false;
        if (sr_model_needs_color_detect(v.modelIndex))
        {
            isGrayscale = sr_is_grayscale_image(v);
        }
        int resolvedModelIndex = sr_resolve_model_index(v.modelIndex, v.inHeight, isGrayscale);
        if (resolvedModelIndex != v.modelIndex)
        {
            sr_printf(stdout, "[SR_VULKAN] thread:%d, auto model %s (h:%d, gray:%d) -> %s (index:%d)\n",
                ltp->thread_id, sr_get_model_name(v.modelIndex).c_str(), v.inHeight, isGrayscale ? 1 : 0,
                sr_get_model_name(resolvedModelIndex).c_str(), resolvedModelIndex);
            v.modelIndex = resolvedModelIndex;
        }
        std::shared_ptr<const SuperResolution> waifu2x;
        int sts = sr_check_init_model(v.modelIndex, ltp, waifu2x);
        if (sts < 0 || !waifu2x)
        {
            v.err = sr_get_error();
            v.err_code = "model_error";
            v.isSuc = false;
            Tosave.put(v);
            continue;
        }

        bool tta = sr_is_tta_model_index(v.modelIndex);
        sr_process_data(v, waifu2x.get(), tta, ltp);
    }
    delete ltp;
    return NULL;
}

void* sr_to_stop(void* args)
{
    (void)args;
    sr_finalize_stop();
    return 0;
}

const char* sr_engine_to_string(SrEngine engine)
{
    switch (engine)
    {
    case SrEngine::Waifu2x:
        return "waifu2x";
    case SrEngine::RealCUGAN:
        return "realcugan";
    case SrEngine::RealSR:
        return "realsr";
    case SrEngine::RealESRGAN:
        return "realesrgan";
    }
    return "realesrgan";
}

bool sr_parse_engine(const char* engineStr, SrEngine& outEngine)
{
    if (!engineStr || engineStr[0] == '\0')
    {
        outEngine = SrEngine::RealESRGAN;
        return true;
    }
    std::string lower;
    for (const char* p = engineStr; *p; ++p)
    {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (lower == "waifu2x")
    {
        outEngine = SrEngine::Waifu2x;
        return true;
    }
    if (lower == "realcugan")
    {
        outEngine = SrEngine::RealCUGAN;
        return true;
    }
    if (lower == "realsr")
    {
        outEngine = SrEngine::RealSR;
        return true;
    }
    if (lower == "realesrgan")
    {
        outEngine = SrEngine::RealESRGAN;
        return true;
    }
    return false;
}

static bool sr_engine_supports_cpu(SrEngine engine)
{
    (void)engine;
    return true;
}

static std::unique_ptr<SuperResolution> sr_create_engine(
    SrEngine engine, int gpuId, bool tta_mode, int num_threads, const char* name)
{
    switch (engine)
    {
    case SrEngine::Waifu2x:
        return std::unique_ptr<SuperResolution>(new Waifu2x(gpuId, tta_mode, num_threads, name));
    case SrEngine::RealCUGAN:
    {
        RealCUGAN* model = new RealCUGAN(gpuId, tta_mode, num_threads, name);
        model->syncgap = RealcuganSyncgap;
        return std::unique_ptr<SuperResolution>(model);
    }
    case SrEngine::RealSR:
        return std::unique_ptr<SuperResolution>(new RealSR(gpuId, tta_mode, num_threads, name));
    case SrEngine::RealESRGAN:
        return std::unique_ptr<SuperResolution>(new RealESRGAN(gpuId, tta_mode, num_threads, name));
    }
    return nullptr;
}

static void sr_resolve_model_paths(const SrModelInfo& info, SrPath& paramPath, SrPath& binPath)
{
#if _WIN32
    std::wstring wdir = utf8_to_wstring(info.modelDir);
    std::wstring wfile = utf8_to_wstring(info.fileName);
    std::wstring baseDir = (sr_get_path_size_locked() > 0) ? std::wstring(GlobalModelPath) : std::wstring(DefaultModelPath);
    std::wstring fullDir;
    bool isAbs = (!wdir.empty() && ((wdir.size() >= 2 && wdir[1] == L':') || wdir[0] == L'/' || wdir[0] == L'\\'));
    if (wdir.empty())
    {
        fullDir = baseDir;
    }
    else if (isAbs || baseDir.empty())
    {
        fullDir = wdir;
    }
    else
    {
        fullDir = baseDir + L"/" + wdir;
    }
    paramPath = fullDir.empty() ? (wfile + L".param") : (fullDir + L"/" + wfile + L".param");
    binPath = fullDir.empty() ? (wfile + L".bin") : (fullDir + L"/" + wfile + L".bin");
#else
    std::string baseDir = (sr_get_path_size_locked() > 0) ? std::string(GlobalModelPath) : std::string(DefaultModelPath);
    std::string fullDir;
    bool isAbs = (!info.modelDir.empty() && info.modelDir[0] == '/');
    if (info.modelDir.empty())
    {
        fullDir = baseDir;
    }
    else if (isAbs || baseDir.empty())
    {
        fullDir = info.modelDir;
    }
    else
    {
        fullDir = baseDir + "/" + info.modelDir;
    }
    paramPath = fullDir.empty() ? (info.fileName + ".param") : (fullDir + "/" + info.fileName + ".param");
    binPath = fullDir.empty() ? (info.fileName + ".bin") : (fullDir + "/" + info.fileName + ".bin");
#endif
}

static int sr_register_model_locked(
    const char* modelName,
    const char* modelDir,
    int scale,
    int prepadding,
    SrEngine engine,
    int noise,
    const char* fileName,
    bool isBuiltin)
{
    std::string nameStr(modelName);
    std::string dirStr = modelDir ? std::string(modelDir) : std::string();
    std::string fileStr = (fileName && fileName[0] != '\0') ? std::string(fileName) : nameStr;

    for (size_t i = 0; i < RegisteredModels.size(); ++i)
    {
        SrModelInfo& existing = RegisteredModels[i];
        if (existing.isRemoved || existing.isBuiltin != isBuiltin)
            continue;
        if (existing.name == nameStr && existing.modelDir == dirStr)
        {
            bool changed = (existing.fileName != fileStr
                || existing.engine != engine
                || existing.scale != scale
                || existing.noise != noise
                || existing.prepadding != prepadding);
            if (changed)
            {
                existing.fileName = fileStr;
                existing.engine = engine;
                existing.scale = scale;
                existing.noise = noise;
                existing.prepadding = prepadding;
                auto cached = SharedModels.find(static_cast<int>(i));
                if (cached != SharedModels.end())
                {
                    SharedModelsLru.erase(cached->second.lruIt);
                    SharedModels.erase(cached);
                }
            }
            return existing.index;
        }
    }

    int modelKey = static_cast<int>(RegisteredModels.size());
    SrModelInfo info;
    info.index = sr_model_key_to_index(modelKey);
    info.name = nameStr;
    info.modelDir = dirStr;
    info.fileName = fileStr;
    info.engine = engine;
    info.scale = scale;
    info.noise = noise;
    info.prepadding = prepadding;
    info.isBuiltin = isBuiltin;
    RegisteredModels.push_back(info);
    return info.index;
}

static int sr_find_model_index_by_name_locked(const char* name)
{
    if (!name)
        return -1;
    for (size_t i = 0; i < RegisteredModels.size(); ++i)
    {
        if (!RegisteredModels[i].isRemoved && RegisteredModels[i].name == name)
            return RegisteredModels[i].index;
    }
    return -1;
}

static int sr_register_auto_model_locked(
    const char* modelName,
    const char* modelDir,
    int scale,
    int prepadding,
    SrEngine engine,
    const std::vector<SrHeightModelRule>& rules,
    bool isBuiltin)
{
    int modelKey = static_cast<int>(RegisteredModels.size());
    SrModelInfo info;
    info.index = sr_model_key_to_index(modelKey);
    info.name = modelName;
    info.modelDir = modelDir ? std::string(modelDir) : std::string();
    info.fileName.clear();
    info.engine = engine;
    info.scale = scale;
    info.noise = -1;
    info.prepadding = prepadding;
    info.isBuiltin = isBuiltin;
    info.heightRules = rules;
    RegisteredModels.push_back(info);
    return info.index;
}

static int sr_register_color_auto_model_locked(
    const char* modelName,
    const char* modelDir,
    int scale,
    int prepadding,
    SrEngine engine,
    int colorTargetModelIndex,
    int grayTargetModelIndex,
    bool isBuiltin)
{
    int modelKey = static_cast<int>(RegisteredModels.size());
    SrModelInfo info;
    info.index = sr_model_key_to_index(modelKey);
    info.name = modelName;
    info.modelDir = modelDir ? std::string(modelDir) : std::string();
    info.fileName.clear();
    info.engine = engine;
    info.scale = scale;
    info.noise = -1;
    info.prepadding = prepadding;
    info.isBuiltin = isBuiltin;
    info.colorTargetModelIndex = colorTargetModelIndex;
    info.grayTargetModelIndex = grayTargetModelIndex;
    RegisteredModels.push_back(info);
    return info.index;
}

static bool sr_model_needs_color_detect(int initModel)
{
    int modelKey = sr_model_index_to_key(initModel);
    if (modelKey < 0)
        return false;
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    if (modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
        return false;
    const SrModelInfo& info = RegisteredModels[modelKey];
    return info.colorTargetModelIndex > 0 || info.grayTargetModelIndex > 0;
}

static bool sr_is_grayscale_image(const Task& v)
{
    if (v.inImage.empty() || !v.inImage.front())
        return false;
    const ncnn::Mat& img = *v.inImage.front();
    const int w = img.w;
    const int h = img.h;
    const int c = img.elempack;
    if (w <= 0 || h <= 0 || (c != 3 && c != 4) || !img.data)
        return false;

    const bool is16 = sr_is_16bit_mat(img);
    const unsigned char* data8 = static_cast<const unsigned char*>(img.data);
    const uint16_t* data16 = static_cast<const uint16_t*>(img.data);
    const size_t totalPixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    const size_t step = (totalPixels > 65536) ? (totalPixels / 65536) : 1;

    size_t validPixels = 0;
    size_t coloredPixels = 0;
    size_t vividPixels = 0;

    for (size_t idx = 0; idx < totalPixels; idx += step)
    {
        int r, g, b;
        if (is16)
        {
            const uint16_t* px = data16 + idx * static_cast<size_t>(c);
            if (c == 4 && (px[3] >> 8) < 16)
                continue;
            r = px[0] >> 8;
            g = px[1] >> 8;
            b = px[2] >> 8;
        }
        else
        {
            const unsigned char* px = data8 + idx * static_cast<size_t>(c);
            if (c == 4 && px[3] < 16)
                continue;
            r = px[0];
            g = px[1];
            b = px[2];
        }
        ++validPixels;
        int maxv = std::max(r, std::max(g, b));
        int minv = std::min(r, std::min(g, b));
        int diff = maxv - minv;
        if (diff > 24)
        {
            ++coloredPixels;
            if (diff > 48)
                ++vividPixels;
        }
    }

    if (validPixels == 0)
        return true;

    // Color if >= 1.0% visible pixels have chroma diff > 24 or >= 0.2% have chroma diff > 48
    if (coloredPixels * 100 >= validPixels)
        return false;
    if (vividPixels * 500 >= validPixels)
        return false;
    return true;
}

static int sr_resolve_model_index_locked(int initModel, int inHeight, bool isGrayscale)
{
    if (initModel < 1)
        return initModel;

    bool tta = sr_is_tta_model_index(initModel);
    int curIndex = initModel;

    for (int depth = 0; depth < 4; ++depth)
    {
        int modelKey = sr_model_index_to_key(curIndex);
        if (modelKey < 0 || modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
            return curIndex;

        const SrModelInfo& info = RegisteredModels[modelKey];
        int nextTarget = -1;

        if (info.colorTargetModelIndex > 0 || info.grayTargetModelIndex > 0)
        {
            nextTarget = isGrayscale ? info.grayTargetModelIndex : info.colorTargetModelIndex;
            if (nextTarget <= 0)
                nextTarget = isGrayscale ? info.colorTargetModelIndex : info.grayTargetModelIndex;
        }
        else if (!info.heightRules.empty())
        {
            for (size_t i = 0; i < info.heightRules.size(); ++i)
            {
                const SrHeightModelRule& rule = info.heightRules[i];
                if (rule.maxHeight <= 0 || inHeight <= rule.maxHeight)
                {
                    nextTarget = rule.targetModelIndex;
                    break;
                }
            }
            if (nextTarget <= 0)
                nextTarget = info.heightRules.back().targetModelIndex;
        }
        else
        {
            return curIndex;
        }

        if (nextTarget <= 0)
            return curIndex;
        curIndex = nextTarget + (tta ? 1 : 0);
    }
    return curIndex;
}

static void ensure_builtin_models_registered_locked()
{
    if (BuiltinModelsInitialized)
        return;
    BuiltinModelsInitialized = true;

    struct BuiltinModelEntry
    {
        const char* name;
        const char* modelDir;
        SrEngine engine;
        int scale;
        int noise;
        int prepadding;
        const char* fileName; // NULL or "" means same as name
    };

    static const BuiltinModelEntry BuiltinModels[] = {
        // Waifu2x CUnet
        {"WAIFU2X_CUNET_UP1X_DENOISE0X", "waifu2x/models-cunet", SrEngine::Waifu2x, 1, 0, 28, "noise0_model"},
        {"WAIFU2X_CUNET_UP1X_DENOISE1X", "waifu2x/models-cunet", SrEngine::Waifu2x, 1, 1, 28, "noise1_model"},
        {"WAIFU2X_CUNET_UP1X_DENOISE2X", "waifu2x/models-cunet", SrEngine::Waifu2x, 1, 2, 28, "noise2_model"},
        {"WAIFU2X_CUNET_UP1X_DENOISE3X", "waifu2x/models-cunet", SrEngine::Waifu2x, 1, 3, 28, "noise3_model"},
        {"WAIFU2X_CUNET_UP2X", "waifu2x/models-cunet", SrEngine::Waifu2x, 2, -1, 18, "scale2.0x_model"},
        {"WAIFU2X_CUNET_UP2X_DENOISE0X", "waifu2x/models-cunet", SrEngine::Waifu2x, 2, 0, 18, "noise0_scale2.0x_model"},
        {"WAIFU2X_CUNET_UP2X_DENOISE1X", "waifu2x/models-cunet", SrEngine::Waifu2x, 2, 1, 18, "noise1_scale2.0x_model"},
        {"WAIFU2X_CUNET_UP2X_DENOISE2X", "waifu2x/models-cunet", SrEngine::Waifu2x, 2, 2, 18, "noise2_scale2.0x_model"},
        {"WAIFU2X_CUNET_UP2X_DENOISE3X", "waifu2x/models-cunet", SrEngine::Waifu2x, 2, 3, 18, "noise3_scale2.0x_model"},

        // Waifu2x UpConv-7 Anime
        {"WAIFU2X_ANIME_UP2X", "waifu2x/models-upconv_7_anime_style_art_rgb", SrEngine::Waifu2x, 2, -1, 7, "scale2.0x_model"},
        {"WAIFU2X_ANIME_UP2X_DENOISE0X", "waifu2x/models-upconv_7_anime_style_art_rgb", SrEngine::Waifu2x, 2, 0, 7, "noise0_scale2.0x_model"},
        {"WAIFU2X_ANIME_UP2X_DENOISE1X", "waifu2x/models-upconv_7_anime_style_art_rgb", SrEngine::Waifu2x, 2, 1, 7, "noise1_scale2.0x_model"},
        {"WAIFU2X_ANIME_UP2X_DENOISE2X", "waifu2x/models-upconv_7_anime_style_art_rgb", SrEngine::Waifu2x, 2, 2, 7, "noise2_scale2.0x_model"},
        {"WAIFU2X_ANIME_UP2X_DENOISE3X", "waifu2x/models-upconv_7_anime_style_art_rgb", SrEngine::Waifu2x, 2, 3, 7, "noise3_scale2.0x_model"},

        // Waifu2x UpConv-7 Photo
        {"WAIFU2X_PHOTO_UP2X", "waifu2x/models-upconv_7_photo", SrEngine::Waifu2x, 2, -1, 7, "scale2.0x_model"},
        {"WAIFU2X_PHOTO_UP2X_DENOISE0X", "waifu2x/models-upconv_7_photo", SrEngine::Waifu2x, 2, 0, 7, "noise0_scale2.0x_model"},
        {"WAIFU2X_PHOTO_UP2X_DENOISE1X", "waifu2x/models-upconv_7_photo", SrEngine::Waifu2x, 2, 1, 7, "noise1_scale2.0x_model"},
        {"WAIFU2X_PHOTO_UP2X_DENOISE2X", "waifu2x/models-upconv_7_photo", SrEngine::Waifu2x, 2, 2, 7, "noise2_scale2.0x_model"},
        {"WAIFU2X_PHOTO_UP2X_DENOISE3X", "waifu2x/models-upconv_7_photo", SrEngine::Waifu2x, 2, 3, 7, "noise3_scale2.0x_model"},

        // Real-CUGAN Pro
        {"REALCUGAN_PRO_UP2X", "realcugan/models-pro", SrEngine::RealCUGAN, 2, -1, 18, "up2x-no-denoise"},
        {"REALCUGAN_PRO_UP2X_CONSERVATIVE", "realcugan/models-pro", SrEngine::RealCUGAN, 2, -1, 18, "up2x-conservative"},
        {"REALCUGAN_PRO_UP2X_DENOISE3X", "realcugan/models-pro", SrEngine::RealCUGAN, 2, 3, 18, "up2x-denoise3x"},
        {"REALCUGAN_PRO_UP3X", "realcugan/models-pro", SrEngine::RealCUGAN, 3, -1, 14, "up3x-no-denoise"},
        {"REALCUGAN_PRO_UP3X_CONSERVATIVE", "realcugan/models-pro", SrEngine::RealCUGAN, 3, -1, 14, "up3x-conservative"},
        {"REALCUGAN_PRO_UP3X_DENOISE3X", "realcugan/models-pro", SrEngine::RealCUGAN, 3, 3, 14, "up3x-denoise3x"},

        // Real-CUGAN SE
        {"REALCUGAN_SE_UP2X", "realcugan/models-se", SrEngine::RealCUGAN, 2, -1, 18, "up2x-no-denoise"},
        {"REALCUGAN_SE_UP2X_CONSERVATIVE", "realcugan/models-se", SrEngine::RealCUGAN, 2, -1, 18, "up2x-conservative"},
        {"REALCUGAN_SE_UP2X_DENOISE1X", "realcugan/models-se", SrEngine::RealCUGAN, 2, 1, 18, "up2x-denoise1x"},
        {"REALCUGAN_SE_UP2X_DENOISE2X", "realcugan/models-se", SrEngine::RealCUGAN, 2, 2, 18, "up2x-denoise2x"},
        {"REALCUGAN_SE_UP2X_DENOISE3X", "realcugan/models-se", SrEngine::RealCUGAN, 2, 3, 18, "up2x-denoise3x"},
        {"REALCUGAN_SE_UP3X", "realcugan/models-se", SrEngine::RealCUGAN, 3, -1, 14, "up3x-no-denoise"},
        {"REALCUGAN_SE_UP3X_CONSERVATIVE", "realcugan/models-se", SrEngine::RealCUGAN, 3, -1, 14, "up3x-conservative"},
        {"REALCUGAN_SE_UP3X_DENOISE3X", "realcugan/models-se", SrEngine::RealCUGAN, 3, 3, 14, "up3x-denoise3x"},
        {"REALCUGAN_SE_UP4X", "realcugan/models-se", SrEngine::RealCUGAN, 4, -1, 19, "up4x-no-denoise"},
        {"REALCUGAN_SE_UP4X_CONSERVATIVE", "realcugan/models-se", SrEngine::RealCUGAN, 4, -1, 19, "up4x-conservative"},
        {"REALCUGAN_SE_UP4X_DENOISE3X", "realcugan/models-se", SrEngine::RealCUGAN, 4, 3, 19, "up4x-denoise3x"},

        // Real-CUGAN NOSE
        {"REALCUGAN_NOSE_UP2X_DENOISE", "realcugan/models-nose", SrEngine::RealCUGAN, 2, 0, 18, "up2x-no-denoise"},

        // RealSR
        {"REALSR_DF2K_UP4X", "realsr/models-DF2K", SrEngine::RealSR, 4, -1, 10, "x4"},

        // Real-ESRGAN
        {"REALESRGAN_ANIMAVIDEOV3_UP2X", "realesrgan", SrEngine::RealESRGAN, 2, -1, 10, "realesr-animevideov3-x2"},
        {"REALESRGAN_ANIMAVIDEOV3_UP3X", "realesrgan", SrEngine::RealESRGAN, 3, -1, 10, "realesr-animevideov3-x3"},
        {"REALESRGAN_ANIMAVIDEOV3_UP4X", "realesrgan", SrEngine::RealESRGAN, 4, -1, 10, "realesr-animevideov3-x4"},
        {"REALESRGAN_X4PLUS_UP4X", "realesrgan", SrEngine::RealESRGAN, 4, -1, 10, "realesrgan-x4plus"},
        {"REALESRGAN_X4PLUSANIME_UP4X", "realesrgan", SrEngine::RealESRGAN, 4, -1, 10, "realesrgan-x4plus-anime"},
        
        // apisr
        {"APISR_RRDB_UP2X", "apisr", SrEngine::RealESRGAN, 2, -1, 10, "2x_APISR_RRDB_GAN_generator"},
        {"APISR_RRDB_UP4X", "apisr", SrEngine::RealESRGAN, 4, -1, 10, "4x_APISR_RRDB_GAN_generator"},
        
        // ClearReality
        {"CLEAR_REALITY_V1_SOFT_UP4X", "ClearReality", SrEngine::RealESRGAN, 4, -1, 10, "4x-ClearRealityV1_Soft-fp16"},
        {"CLEAR_REALITY_V1_UP4X", "ClearReality", SrEngine::RealESRGAN, 4, -1, 10, "4x-ClearRealityV1-fp16"},

        // Ani4K
        {"ANI4KV2_G6I2_COMPACT_UP2X", "ani4k", SrEngine::RealESRGAN, 2, -1, 10, "2x_Ani4Kv2_G6i2_Compact_107500"},
        {"ANI4KV2_G6I2_ULTRACOMPACT_UP2X", "ani4k", SrEngine::RealESRGAN, 2, -1, 10, "2x_Ani4Kv2_G6i2_UltraCompact_105K"},

        // Nomos
        {"NOMOS8K_SPAN_OTF_WEAK_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomos8k_span_otf_weak_fp16"},
        {"NOMOS8K_SPAN_OTF_MEDIUM_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomos8k_span_otf_medium_fp16"},
        {"NOMOS8K_SPAN_OTF_STRONG_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomos8k_span_otf_strong_fp16"},
        {"NOMOS8K_SC_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomos8kSC_fp16"},
        {"NOMOS_WEBPHOTO_ESRGAN_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomosWebPhoto_esrgan_fp16"},

        // JaNai (AnimeJaNai / IllustrationJaNai / MangaJaNai)
        {"ANIMEJANAI_HD_V3_COMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3_Compact"},
        {"ANIMEJANAI_HD_V3_ULTRACOMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3_UltraCompact"},
        {"ANIMEJANAI_HD_V3_SUPERULTRACOMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3_SuperUltraCompact"},
        {"ANIMEJANAI_HD_V3SHARP1_COMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3Sharp1_Compact"},
        {"ANIMEJANAI_HD_V3SHARP1_ULTRACOMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3Sharp1_UltraCompact"},
        {"ANIMEJANAI_HD_V3SHARP1_SUPERULTRACOMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_HD_V3Sharp1_SuperUltraCompact"},
        {"ANIMEJANAI_SD_V1BETA34_COMPACT_UP2X", "janai/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_AnimeJaNai_SD_V1beta34_Compact"},
        {"ILLUSTRATIONJANAI_V1_ESRGAN_UP2X", "janai/Illustration", SrEngine::RealESRGAN, 2, -1, 10, "2x_IllustrationJaNai_V1_ESRGAN_120k"},
        {"ILLUSTRATIONJANAI_V1_ESRGAN_UP4X", "janai/Illustration", SrEngine::RealESRGAN, 4, -1, 10, "4x_IllustrationJaNai_V1_ESRGAN_135k"},
        {"ILLUSTRATIONJANAI_V3DENOISE_SPAN_S_UP2X", "janai/Illustration", SrEngine::RealESRGAN, 2, -1, 10, "2x_IllustrationJaNai_V3denoise_SPAN_S_30k_fp16"},
        {"ILLUSTRATIONJANAI_V3DETAIL_SPAN_S_UP2X", "janai/Illustration", SrEngine::RealESRGAN, 2, -1, 10, "2x_IllustrationJaNai_V3detail_SPAN_S_40k_fp16"},
        {"MANGAJANAI_1200P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1200p_V1_ESRGAN_70k"},
        {"MANGAJANAI_1300P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1300p_V1_ESRGAN_75k"},
        {"MANGAJANAI_1400P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1400p_V1_ESRGAN_70k"},
        {"MANGAJANAI_1500P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1500p_V1_ESRGAN_90k"},
        {"MANGAJANAI_1600P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1600p_V1_ESRGAN_90k"},
        {"MANGAJANAI_1920P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_1920p_V1_ESRGAN_70k"},
        {"MANGAJANAI_2048P_V1_ESRGAN_UP2X", "janai/Manga", SrEngine::RealESRGAN, 2, -1, 10, "2x_MangaJaNai_2048p_V1_ESRGAN_95k"},
        {"MANGAJANAI_1200P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1200p_V1_ESRGAN_70k"},
        {"MANGAJANAI_1300P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1300p_V1_ESRGAN_75k"},
        {"MANGAJANAI_1400P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1400p_V1_ESRGAN_105k"},
        {"MANGAJANAI_1500P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1500p_V1_ESRGAN_105k"},
        {"MANGAJANAI_1600P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1600p_V1_ESRGAN_70k"},
        {"MANGAJANAI_1920P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_1920p_V1_ESRGAN_105k"},
        {"MANGAJANAI_2048P_V1_ESRGAN_UP4X", "janai/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x_MangaJaNai_2048p_V1_ESRGAN_70k"},

        // Other (Anime / Manga / Photo)
        {"MODERN_SPANIMATION_V2_UP2X", "other/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x_ModernSpanimationV2-fp16"},
        {"ANIMESHARP_UP4X", "other/Anime", SrEngine::RealESRGAN, 4, -1, 10, "4x-AnimeSharp-fp16"},
        {"MANGA109_ATTEMPT_UP4X", "other/Manga", SrEngine::RealESRGAN, 4, -1, 10, "4x-Manga109Attempt-fp16"},
        {"ULTRASHARP_UP4X", "other/Photo", SrEngine::RealESRGAN, 4, -1, 10, "4x-UltraSharp-fp16"},
        {"REMACRI_UP4X", "other/Photo", SrEngine::RealESRGAN, 4, -1, 10, "4x_foolhardy_Remacri-fp16"},

        // NMKD
        {"NMKD_SIAX_UP4X", "NMKD", SrEngine::RealESRGAN, 4, -1, 10, "4x_NMKD-Siax_200k-fp16"},
        {"NMKD_SUPERSCALE_SP_UP4X", "NMKD", SrEngine::RealESRGAN, 4, -1, 10, "4x_NMKD-Superscale-SP_178000_G-fp16"},

        // Modern CNN (RCAN / RealPLKSR)
        {"ANIMESHARP_V4_RCAN_UP2X", "other/Anime", SrEngine::RealESRGAN, 2, -1, 10, "2x-AnimeSharpV4_RCAN-fp16"},
        {"ULTRASHARP_V2_LITE_UP4X", "other/Photo", SrEngine::RealESRGAN, 4, -1, 10, "4x-UltraSharpV2_Lite-fp16"},
        {"NOMOS2_REALPLKSR_DYSAMPLE_UP4X", "nomos", SrEngine::RealESRGAN, 4, -1, 10, "4xNomos2_realplksr_dysample_fp16"},

    };

    const size_t count = sizeof(BuiltinModels) / sizeof(BuiltinModels[0]);
    RegisteredModels.reserve(count + 4);
    for (size_t i = 0; i < count; ++i)
    {
        const BuiltinModelEntry& m = BuiltinModels[i];
        sr_register_model_locked(m.name, m.modelDir, m.scale, m.prepadding, m.engine, m.noise, m.fileName, true);
    }

    // MangaJaNai auto height-routed models (midpoint buckets across 1200p..2048p)
    {
        std::vector<SrHeightModelRule> rules2x = {
            {1250, sr_find_model_index_by_name_locked("MANGAJANAI_1200P_V1_ESRGAN_UP2X")},
            {1350, sr_find_model_index_by_name_locked("MANGAJANAI_1300P_V1_ESRGAN_UP2X")},
            {1450, sr_find_model_index_by_name_locked("MANGAJANAI_1400P_V1_ESRGAN_UP2X")},
            {1550, sr_find_model_index_by_name_locked("MANGAJANAI_1500P_V1_ESRGAN_UP2X")},
            {1760, sr_find_model_index_by_name_locked("MANGAJANAI_1600P_V1_ESRGAN_UP2X")},
            {1984, sr_find_model_index_by_name_locked("MANGAJANAI_1920P_V1_ESRGAN_UP2X")},
            {0,    sr_find_model_index_by_name_locked("MANGAJANAI_2048P_V1_ESRGAN_UP2X")},
        };
        int mangaAuto2x = sr_register_auto_model_locked("MANGAJANAI_AUTO_UP2X", "janai", 2, 10, SrEngine::RealESRGAN, rules2x, true);

        std::vector<SrHeightModelRule> rules4x = {
            {1250, sr_find_model_index_by_name_locked("MANGAJANAI_1200P_V1_ESRGAN_UP4X")},
            {1350, sr_find_model_index_by_name_locked("MANGAJANAI_1300P_V1_ESRGAN_UP4X")},
            {1450, sr_find_model_index_by_name_locked("MANGAJANAI_1400P_V1_ESRGAN_UP4X")},
            {1550, sr_find_model_index_by_name_locked("MANGAJANAI_1500P_V1_ESRGAN_UP4X")},
            {1760, sr_find_model_index_by_name_locked("MANGAJANAI_1600P_V1_ESRGAN_UP4X")},
            {1984, sr_find_model_index_by_name_locked("MANGAJANAI_1920P_V1_ESRGAN_UP4X")},
            {0,    sr_find_model_index_by_name_locked("MANGAJANAI_2048P_V1_ESRGAN_UP4X")},
        };
        int mangaAuto4x = sr_register_auto_model_locked("MANGAJANAI_AUTO_UP4X", "janai", 4, 10, SrEngine::RealESRGAN, rules4x, true);

        // JaNai auto color/grayscale routers: color -> IllustrationJaNai V1 ESRGAN, grayscale -> MangaJaNai Auto
        sr_register_color_auto_model_locked(
            "JANAI_AUTO_ESRGAN_UP2X",
            "janai",
            2,
            10,
            SrEngine::RealESRGAN,
            sr_find_model_index_by_name_locked("ILLUSTRATIONJANAI_V1_ESRGAN_UP2X"),
            mangaAuto2x,
            true);

        sr_register_color_auto_model_locked(
            "JANAI_AUTO_ESRGAN_UP4X",
            "janai",
            4,
            10,
            SrEngine::RealESRGAN,
            sr_find_model_index_by_name_locked("ILLUSTRATIONJANAI_V1_ESRGAN_UP4X"),
            mangaAuto4x,
            true);
    }
}

void sr_init_builtin_models()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
}

int sr_register_model(
    const char* modelName,
    const char* modelDir,
    int scale,
    int prepadding,
    SrEngine engine,
    int noise,
    const char* fileName,
    bool isBuiltin)
{
    if (!modelName || modelName[0] == '\0')
    {
        sr_set_error("invalid modelName");
        return -1;
    }
    if (scale < 1 || scale > 4)
    {
        sr_set_error("invalid scale, must be 1, 2, 3, or 4");
        return -1;
    }
    if (prepadding < -1)
    {
        sr_set_error("invalid prepadding");
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    return sr_register_model_locked(modelName, modelDir, scale, prepadding, engine, noise, fileName, isBuiltin);
}

int sr_unregister_model(int modelIndex)
{
    int modelKey = sr_model_index_to_key(modelIndex);
    if (modelKey < 0)
    {
        sr_set_error("invalid model index");
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    if (modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
    {
        sr_set_error("invalid model index");
        return -1;
    }
    if (RegisteredModels[modelKey].isBuiltin)
    {
        sr_set_error("cannot unregister builtin model");
        return -1;
    }
    RegisteredModels[modelKey].isRemoved = true;
    auto cached = SharedModels.find(modelKey);
    if (cached != SharedModels.end())
    {
        SharedModelsLru.erase(cached->second.lruIt);
        SharedModels.erase(cached);
    }
    return 0;
}

std::vector<SrModelInfo> sr_get_model_list()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    std::vector<SrModelInfo> active;
    active.reserve(RegisteredModels.size());
    for (size_t i = 0; i < RegisteredModels.size(); ++i)
    {
        if (!RegisteredModels[i].isRemoved)
        {
            active.push_back(RegisteredModels[i]);
        }
    }
    return active;
}

std::string sr_get_model_name(int initModel)
{
    int modelKey = sr_model_index_to_key(initModel);
    if (modelKey < 0)
        return std::string();
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    if (modelKey < static_cast<int>(RegisteredModels.size()) && !RegisteredModels[modelKey].isRemoved)
    {
        if (sr_is_tta_model_index(initModel))
        {
            return RegisteredModels[modelKey].name + "_TTA";
        }
        return RegisteredModels[modelKey].name;
    }
    return std::string();
}

int sr_resolve_model_index(int initModel, int inHeight, bool isGrayscale)
{
    if (initModel < 1)
        return initModel;
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();
    return sr_resolve_model_index_locked(initModel, inHeight, isGrayscale);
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

#if _WIN32
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
#endif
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

int sr_get_path_size()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    return static_cast<int>(sr_get_path_size_locked());
}

int sr_init_default_path(const SrChar* modelPath2)
{
    std::lock_guard<std::mutex> lock(g_load_model);
#if _WIN32
    if (modelPath2)
    {
        memset(DefaultModelPath, 0, sizeof(DefaultModelPath));
        wcsncpy(DefaultModelPath, modelPath2, 1023);
        DefaultModelPath[1023] = L'\0';
    }
#else
    if (modelPath2)
    {
        memset(DefaultModelPath, 0, sizeof(DefaultModelPath));
        strncpy(DefaultModelPath, modelPath2, 1023);
        DefaultModelPath[1023] = '\0';
    }
#endif
    return 0;
}

int sr_init_path(const SrChar* modelPath2)
{
    std::lock_guard<std::mutex> lock(g_load_model);
#if _WIN32
    if (modelPath2)
    {
        SrChar nextPath[1024] = {0};
        wcsncpy(nextPath, modelPath2, 1023);
        nextPath[1023] = L'\0';
        if (wcscmp(GlobalModelPath, nextPath) != 0)
        {
            memcpy(GlobalModelPath, nextPath, sizeof(GlobalModelPath));
            clear_shared_models_locked();
        }
    }
#else
    if (modelPath2)
    {
        SrChar nextPath[1024] = {0};
        strncpy(nextPath, modelPath2, 1023);
        nextPath[1023] = '\0';
        if (strcmp(GlobalModelPath, nextPath) != 0)
        {
            memcpy(GlobalModelPath, nextPath, sizeof(GlobalModelPath));
            clear_shared_models_locked();
        }
    }
#endif
    return 0;
}

int sr_set_thread_num(int decodeThreadNum, int procThreadNum, int encodeThreadNum) {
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
    g_sync_only_mode = (decodeThreadNum == 0 && procThreadNum == 0 && encodeThreadNum == 0);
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
        syncOnly = g_sync_only_mode;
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
        NumThreads = jobs_proc;
    }
    else
    {
        (void)ncnn::get_gpu_info(gpuId2).compute_queue_count();
        NumThreads = 1;
    }
    sr_init_builtin_models();
    int modelLen = static_cast<int>(sr_get_model_list().size());
    sr_printf(stdout, "[SR_VULKAN] init thread num, decode:%d, proc:%d, encode:%d, model num:%d\n", TotalJobsDecode, TotalJobsProc, TotalJobsEncode, modelLen);

    IsExitFlag = false;
    GpuId = gpuId2;
    clear_shared_models();

    if (!syncOnly)
    {
        ProcThreads.resize(TotalJobsProc);
        for (int j = 0; j < TotalJobsDecode; j++)
        {
            ncnn::Thread* save_thread = new ncnn::Thread(sr_decode);
            OtherThreads.push_back(save_thread);
        }
        for (int j = 0; j < TotalJobsEncode; j++)
        {
            ncnn::Thread *load_thread = new ncnn::Thread(sr_encode);
            OtherThreads.push_back(load_thread);
        }

        int total_jobs_proc_id = 0;
        for (int j = 0; j < TotalJobsProc; j++)
        {
            LoadThreadParams* ltp = new LoadThreadParams();
            ltp->thread_id = j + 1;
            ProcThreads[total_jobs_proc_id++] = new ncnn::Thread(sr_proc, (void*)ltp);
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_state = SrLifecycleState::READY;
        g_lifecycle_transitioning = false;
    }
    g_lifecycle_cv.notify_all();
    return 0;
}

int sr_check_init_model(int initModel, LoadThreadParams* ltp, std::shared_ptr<const SuperResolution>& outModel)
{
    std::lock_guard<std::mutex> lock(g_load_model);
    ensure_builtin_models_registered_locked();

    if (initModel < 1)
    {
        sr_set_error("invalid model index");
        return SrError::NotModel;
    }

    initModel = sr_resolve_model_index_locked(initModel, 0, false);
    int modelKey = sr_model_index_to_key(initModel);
    bool tta = sr_is_tta_model_index(initModel);

    if (modelKey < 0 || modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
    {
        sr_set_error("invalid model index");
        return SrError::NotModel;
    }

    auto it = SharedModels.find(modelKey);
    if (it != SharedModels.end() && it->second.model)
    {
        SharedModelsLru.splice(SharedModelsLru.begin(), SharedModelsLru, it->second.lruIt);
        outModel = it->second.model;
        return 1;
    }

    const SrModelInfo& info = RegisteredModels[modelKey];
    sr_printf(stdout, "[SR_VULKAN] thread:%d, load model %s (file:%s, dir:%s, engine:%s, scale:%d, noise:%d), index:%d\n",
        ltp->thread_id, info.name.c_str(), info.fileName.c_str(), info.modelDir.c_str(),
        sr_engine_to_string(info.engine), info.scale, info.noise, modelKey);

    if (GpuId == -1 && !sr_engine_supports_cpu(info.engine))
    {
#if _WIN32
        sr_printf(stderr, L"[SR_VULKAN] selected engine does not support cpu mode \n");
#else
        sr_printf(stderr, "[SR_VULKAN] selected engine does not support cpu mode \n");
#endif
        sr_set_error("selected engine does not support cpu mode");
        return SrError::NotSupport;
    }

    SrPath paramPath;
    SrPath binPath;
    sr_resolve_model_paths(info, paramPath, binPath);

#if _WIN32
    struct _stat buffer;
    if (_wstat(paramPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, L"[SR_VULKAN] thread:%d, not found path %ls\n", ltp->thread_id, paramPath.c_str());
        sr_set_error("model param file not found");
        return SrError::NotModel;
    }
    if (_wstat(binPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, L"[SR_VULKAN] thread:%d, not found path %ls\n", ltp->thread_id, binPath.c_str());
        sr_set_error("model bin file not found");
        return SrError::NotModel;
    }
#else
    struct stat buffer;
    if (stat(paramPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, "[SR_VULKAN] thread:%d, not found path %s\n", ltp->thread_id, paramPath.c_str());
        sr_set_error("model param file not found");
        return SrError::NotModel;
    }
    if (stat(binPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, "[SR_VULKAN] thread:%d, not found path %s\n", ltp->thread_id, binPath.c_str());
        sr_set_error("model bin file not found");
        return SrError::NotModel;
    }
#endif

    uint32_t heap_budget = (GpuId == -1) ? 4000 : ncnn::get_gpu_device(GpuId)->get_heap_budget();
    evict_shared_models_for_insert();

    std::unique_ptr<SuperResolution> model = sr_create_engine(info.engine, GpuId, tta, NumThreads, info.name.c_str());
    if (!model)
    {
        sr_set_error("unsupported model engine");
        return SrError::NotModel;
    }

    model->scale = info.scale;
    model->noise = info.noise;
    model->prepadding = (info.prepadding >= 0) ? info.prepadding : model->default_prepadding();
    model->tilesize = model->default_tilesize(GpuId, heap_budget);

    if (model->load(paramPath, binPath) != 0)
    {
        sr_set_error("failed to load model");
        return SrError::NotModel;
    }

    std::shared_ptr<const SuperResolution> sharedModel(model.release());
    insert_shared_model(modelKey, sharedModel);
    outModel = sharedModel;
    return 1;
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
    if (g_sync_only_mode)
    {
        if (data)
            free((void*)data);
        sr_set_error("async queue threads disabled");
        return -1;
    }
    Task v;
    AutoTaskId ++;
    v.id = AutoTaskId;
    v.fileDate = (void*)data;
    v.fileSize = size;
    v.callBack = callBack;
    v.modelIndex = modelIndex;
    v.toH = toH;
    v.toW = toW;
    v.scale = scale;
    v.tileSize = tileSize;
    v.webp_quality = GlobalWebpQuality.load();
    v.auto_transfom = GlobalAutoTransform.load();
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

    transform(v.save_format.begin(), v.save_format.end(), v.save_format.begin(), ::tolower);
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
    transform(saveFormat.begin(), saveFormat.end(), saveFormat.begin(), ::tolower);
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
    v.webp_quality = GlobalWebpQuality.load();
    v.auto_transfom = GlobalAutoTransform.load();
    v.save_format = saveFormat;

    if (!is_valid_model_index(v.modelIndex))
    {
        v.err = "invalid model index";
        v.err_code = "model_error";
        v.isSuc = false;
        sr_fill_task_result(v, result, true);
        return 1;
    }

    struct timespec decodeStart;
    timespec_get(&decodeStart, TIME_UTC);
    bool isSuc = to_load(v);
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
        bool isGrayscale = false;
        if (sr_model_needs_color_detect(v.modelIndex))
        {
            isGrayscale = sr_is_grayscale_image(v);
        }
        int resolvedModelIndex = sr_resolve_model_index(v.modelIndex, v.inHeight, isGrayscale);
        if (resolvedModelIndex != v.modelIndex)
        {
            sr_printf(stdout, "[SR_VULKAN] sync, auto model %s (h:%d, gray:%d) -> %s (index:%d)\n",
                sr_get_model_name(v.modelIndex).c_str(), v.inHeight, isGrayscale ? 1 : 0,
                sr_get_model_name(resolvedModelIndex).c_str(), resolvedModelIndex);
            v.modelIndex = resolvedModelIndex;
        }
        LoadThreadParams syncLtp;
        syncLtp.thread_id = -1;
        std::shared_ptr<const SuperResolution> waifu2x;
        int sts = sr_check_init_model(v.modelIndex, &syncLtp, waifu2x);
        if (sts < 0 || !waifu2x)
        {
            v.err = sr_get_error();
            v.err_code = "model_error";
            v.isSuc = false;
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }

        bool tta = sr_is_tta_model_index(v.modelIndex);
        if (!sr_run_inference(v, waifu2x.get(), tta, &syncLtp))
        {
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }
    }

    struct timespec encodeStart;
    timespec_get(&encodeStart, TIME_UTC);
    bool saveSuc = to_save(v);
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
        const char* err = stbi_failure_reason();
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

    if (!is_valid_model_index(v.modelIndex))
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
        bool isGrayscale = false;
        if (sr_model_needs_color_detect(v.modelIndex))
        {
            isGrayscale = sr_is_grayscale_image(v);
        }
        int resolvedModelIndex = sr_resolve_model_index(v.modelIndex, v.inHeight, isGrayscale);
        if (resolvedModelIndex != v.modelIndex)
        {
            sr_printf(stdout, "[SR_VULKAN] sync raw, auto model %s (h:%d, gray:%d) -> %s (index:%d)\n",
                sr_get_model_name(v.modelIndex).c_str(), v.inHeight, isGrayscale ? 1 : 0,
                sr_get_model_name(resolvedModelIndex).c_str(), resolvedModelIndex);
            v.modelIndex = resolvedModelIndex;
        }
        LoadThreadParams syncLtp;
        syncLtp.thread_id = -1;
        std::shared_ptr<const SuperResolution> waifu2x;
        int sts = sr_check_init_model(v.modelIndex, &syncLtp, waifu2x);
        if (sts < 0 || !waifu2x)
        {
            v.err = sr_get_error();
            v.err_code = "model_error";
            v.isSuc = false;
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }

        bool tta = sr_is_tta_model_index(v.modelIndex);
        if (!sr_run_inference(v, waifu2x.get(), tta, &syncLtp))
        {
            v.update_all_ms();
            sr_fill_task_result(v, result, true);
            return 1;
        }
    }

    struct timespec encodeStart;
    timespec_get(&encodeStart, TIME_UTC);
    check_to_resize(v);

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

int sr_convert(const unsigned char* data, unsigned int size, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride)
{
    std::string saveFormat;
    if (format)
        saveFormat = format;
    transform(saveFormat.begin(), saveFormat.end(), saveFormat.begin(), ::tolower);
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
    v.modelIndex = -1;
    v.toH = toH;
    v.toW = toW;
    v.webp_quality = GlobalWebpQuality.load();
    v.auto_transfom = (autoTransformOverride < 0) ? GlobalAutoTransform.load() : (autoTransformOverride != 0);
    v.save_format = saveFormat;

    struct timespec decodeStart;
    timespec_get(&decodeStart, TIME_UTC);
    bool isSuc = to_load(v);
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

    v.outImage = std::move(v.inImage);
    v.inImage.clear();

    struct timespec encodeStart;
    timespec_get(&encodeStart, TIME_UTC);
    bool saveSuc = to_save(v);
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
        const char* err = stbi_failure_reason();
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

int sr_decode_raw(const unsigned char* data, unsigned int size, int maxEdge, int autoTransformOverride, SrDecodeRawResult& result)
{
    result = SrDecodeRawResult();
    if (!data || size == 0)
    {
        result.err = "invalid data";
        result.isSuc = false;
        return 1;
    }

    Task v;
    v.id = 1;
    v.fileDate = const_cast<unsigned char*>(data);
    v.fileSize = static_cast<int>(size);
    v.callBack = 0;
    v.modelIndex = -1;
    v.auto_transfom = (autoTransformOverride < 0) ? GlobalAutoTransform.load() : (autoTransformOverride != 0);

    bool isSuc = to_load(v);
    v.fileDate = NULL;

    if (!isSuc || v.inImage.empty() || !v.inImage.front() || v.inImage.front()->empty())
    {
        result.err = v.err.empty() ? "decode image error" : v.err;
        result.isSuc = false;
        v.clear_in_image();
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    // Keep only the first frame for raw preview decode
    ncnn::Mat* first = v.inImage.front();
    v.inImage.pop_front();
    v.clear_in_image();
    v.outImage.push_back(first);

    const int origW = first->w;
    const int origH = first->h;
    const int origBitDepth = sr_is_16bit_mat(*first) ? 16 : (v.bitDepth > 0 ? v.bitDepth : 8);
    const std::string detectedFormat = v.load_format;

    if (maxEdge > 0)
    {
        const int maxDim = std::max(origW, origH);
        if (maxDim > maxEdge)
        {
            if (origW >= origH)
            {
                v.toW = static_cast<unsigned long>(maxEdge);
                v.toH = static_cast<unsigned long>(std::max(1, static_cast<int>(std::lround(static_cast<double>(origH) * static_cast<double>(maxEdge) / static_cast<double>(origW)))));
            }
            else
            {
                v.toH = static_cast<unsigned long>(maxEdge);
                v.toW = static_cast<unsigned long>(std::max(1, static_cast<int>(std::lround(static_cast<double>(origW) * static_cast<double>(maxEdge) / static_cast<double>(origH)))));
            }
            check_to_resize(v);
        }
    }

    if (!ensure_8bit_outimage(v) || v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
    {
        result.err = "failed to convert decoded image to 8-bit";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    ncnn::Mat* outMat = v.outImage.front();
    const int outW = outMat->w;
    const int outH = outMat->h;
    const int outC = outMat->elempack;
    if (outW <= 0 || outH <= 0 || (outC != 3 && outC != 4))
    {
        result.err = "unsupported decoded channel count";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    const size_t pixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    if (static_cast<size_t>(outH) > SIZE_MAX / static_cast<size_t>(outW) ||
        pixels > SIZE_MAX / static_cast<size_t>(outC))
    {
        result.err = "decoded raw image size overflow";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    const size_t outBytes = pixels * static_cast<size_t>(outC);
    void* outBuf = malloc(outBytes);
    if (!outBuf)
    {
        result.err = "out of memory allocating decoded raw buffer";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    std::memcpy(outBuf, outMat->data, outBytes);
    v.clear_out_image();
    v.iccProfile.clear();

    result.data = outBuf;
    result.dataSize = outBytes;
    result.width = outW;
    result.height = outH;
    result.channels = outC;
    result.origWidth = origW;
    result.origHeight = origH;
    result.bitDepth = origBitDepth;
    result.format = detectedFormat;
    result.err.clear();
    result.isSuc = true;
    return 1;
}

int sr_stop(bool wait)
{
    {
        std::unique_lock<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_cv.wait(lock, []() { return !g_lifecycle_transitioning; });
        if (g_lifecycle_state == SrLifecycleState::UNINIT)
        {
            return 0;
        }
        if (g_lifecycle_state == SrLifecycleState::STOPPING)
        {
            if (wait)
            {
                g_lifecycle_cv.wait(lock, []() { return g_lifecycle_state == SrLifecycleState::UNINIT; });
            }
            return 0;
        }
        g_lifecycle_state = SrLifecycleState::STOPPING;
        IsExitFlag = true;
    }

    sr_clear_queues_internal();
    {
        Task end;
        end.id = -233;
        for (int i = 0; i < TotalJobsDecode; i++)
        {
            Todecode.put(end);
        }
        for (size_t i = 0; i < ProcThreads.size(); i++)
        {
            Toproc.put(end);
        }
        for (int i = 0; i < TotalJobsEncode; i++)
        {
            Toencode.put(end);
        }

        Toproc.broadcast();
        Tosave.broadcast();
        Toencode.broadcast();
        Todecode.broadcast();
    }

    if (wait)
    {
        sr_finalize_stop();
    }
    else
    {
        std::thread(sr_to_stop, nullptr).detach();
    }
    return 0;
}

int sr_clear()
{
    SrLifecycleCallGuard guard(true);
    if (!guard.acquired)
    {
        return 0;
    }
    sr_clear_queues_internal();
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

int sr_set_realcugan_syncgap(int syncgap)
{
    std::lock_guard<std::mutex> lock(g_load_model);
    if (RealcuganSyncgap != syncgap)
    {
        RealcuganSyncgap = syncgap;
        clear_shared_models_locked();
    }
    return 0;
}

int sr_set_model_cache_size(int maxCache)
{
    if (maxCache < 0)
        return -1;
    std::lock_guard<std::mutex> lock(g_load_model);
    MaxSharedModels = static_cast<size_t>(maxCache);
    evict_shared_models_to_limit(MaxSharedModels);
    return 0;
}

int sr_get_model_cache_size()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    return static_cast<int>(MaxSharedModels);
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

int sr_remove(std::set<int> &taskIds)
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

int sr_printf(void* p, const char* fmt, ...)
{
    if (IsDebug.load()) {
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
    if (IsDebug.load()) {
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

void sr_set_error(const char* err)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    ErrMsg = err;
}

std::string sr_get_error()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return ErrMsg;
}

void signal_handler(int signum) {
    /*if (signum == SIGINT) {
        IsExitFlag = true;
        Toencode.broadcast();
        Toproc.broadcast();
        Todecode.broadcast();
        Tosave.broadcast();
    }*/
}
