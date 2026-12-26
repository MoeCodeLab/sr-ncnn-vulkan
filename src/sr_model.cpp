#include "sr_model.h"
#include "sr_model_diag.h"
#include "sr_internal.h"

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstring>
#include <utility>

static std::mutex g_load_model;

static const size_t DEFAULT_MAX_SHARED_MODELS = 6;
static size_t MaxSharedModels = DEFAULT_MAX_SHARED_MODELS;

struct SharedModelEntry
{
    std::shared_ptr<const SuperResolution> model;
    std::list<int>::iterator lruIt;
};

static std::map<int, SharedModelEntry> SharedModels;
static std::list<int> SharedModelsLru;
static uint64_t g_model_epoch = 0;

struct InflightModelLoad
{
    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
    int status = SrError::NotModel;
    std::string err;
    std::shared_ptr<const SuperResolution> model;
};

static std::map<std::pair<int, uint64_t>, std::shared_ptr<InflightModelLoad>> InflightLoads;

static std::vector<SrModelInfo> RegisteredModels;
static bool BuiltinModelsInitialized = false;

static int RealcuganSyncgap = 1;
static SrPath GlobalModelPath;
static SrPath DefaultModelPath;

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

bool sr_is_tta_model_index(int modelIndex)
{
    return modelIndex >= 1 && ((modelIndex - 1) % 2 == 1);
}

static void ensure_builtin_models_registered_locked();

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

static size_t sr_get_path_size_locked()
{
    return GlobalModelPath.size();
}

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
#if SR_HAS_EXCEPTIONS
    try
    {
        SharedModels[modelKey] = entry;
    }
    catch (...)
    {
        SharedModelsLru.pop_front();
        throw;
    }
#else
    SharedModels[modelKey] = entry;
#endif
}

static void clear_shared_models_locked()
{
    ++g_model_epoch;
    SharedModels.clear();
    SharedModelsLru.clear();
}

void sr_model_clear_cache()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    clear_shared_models_locked();
}

void sr_model_reset_custom_and_cache()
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

bool sr_is_valid_model_index(int modelIndex)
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

ncnn::Mutex& sr_spirv_compile_mutex()
{
    static ncnn::Mutex lock;
    return lock;
}

static std::unique_ptr<SuperResolution> sr_create_engine(
    SrEngine engine, int gpuId, bool tta_mode, int num_threads, const char* name, int realcuganSyncgap)
{
    switch (engine)
    {
    case SrEngine::Waifu2x:
        return std::unique_ptr<SuperResolution>(new Waifu2x(gpuId, tta_mode, num_threads, name));
    case SrEngine::RealCUGAN:
    {
        RealCUGAN* model = new RealCUGAN(gpuId, tta_mode, num_threads, name);
        model->syncgap = realcuganSyncgap;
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
                ++g_model_epoch;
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

bool sr_model_needs_color_detect(int initModel)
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
    ++g_model_epoch;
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

int sr_get_path_size()
{
    std::lock_guard<std::mutex> lock(g_load_model);
    return static_cast<int>(sr_get_path_size_locked());
}

int sr_init_default_path(const SrChar* modelPath2)
{
    std::lock_guard<std::mutex> lock(g_load_model);
    if (modelPath2)
    {
        DefaultModelPath = modelPath2;
    }
    return 0;
}

int sr_init_path(const SrChar* modelPath2)
{
    std::lock_guard<std::mutex> lock(g_load_model);
    if (modelPath2)
    {
        SrPath nextPath(modelPath2);
        if (GlobalModelPath != nextPath)
        {
            GlobalModelPath = std::move(nextPath);
            clear_shared_models_locked();
        }
    }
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

int sr_check_init_model(int initModel, LoadThreadParams* ltp, std::shared_ptr<const SuperResolution>& outModel)
{
    if (initModel < 1)
    {
        sr_set_error("invalid model index");
        return SrError::NotModel;
    }

    int modelKey = -1;
    bool tta = false;
    SrModelInfo info;
    SrPath paramPath;
    SrPath binPath;
    int syncgap = 1;
    uint64_t loadEpoch = 0;
    std::shared_ptr<InflightModelLoad> flight;
    bool isLoader = false;

    {
        std::lock_guard<std::mutex> lock(g_load_model);
        ensure_builtin_models_registered_locked();

        initModel = sr_resolve_model_index_locked(initModel, 0, false);
        modelKey = sr_model_index_to_key(initModel);
        tta = sr_is_tta_model_index(initModel);

        if (modelKey < 0 || modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
        {
            sr_set_error("invalid model index");
            return SrError::NotModel;
        }

        // Fast path: cache hit never waits on another model's disk/GPU load.
        auto it = SharedModels.find(modelKey);
        if (it != SharedModels.end() && it->second.model)
        {
            SharedModelsLru.splice(SharedModelsLru.begin(), SharedModelsLru, it->second.lruIt);
            outModel = it->second.model;
            return 1;
        }

        loadEpoch = g_model_epoch;
        const std::pair<int, uint64_t> flightKey(modelKey, loadEpoch);
        auto flightIt = InflightLoads.find(flightKey);
        if (flightIt != InflightLoads.end())
        {
            flight = flightIt->second;
            isLoader = false;
        }
        else
        {
            info = RegisteredModels[modelKey];
            sr_resolve_model_paths(info, paramPath, binPath);
            syncgap = RealcuganSyncgap;
            flight = std::make_shared<InflightModelLoad>();
            InflightLoads[flightKey] = flight;
            isLoader = true;
        }
    }

    if (!isLoader)
    {
        std::unique_lock<std::mutex> waitLock(flight->mtx);
        flight->cv.wait(waitLock, [&flight]() { return flight->done; });
        if (flight->status == 1 && flight->model)
        {
            outModel = flight->model;
            return 1;
        }
        sr_set_error(flight->err.empty() ? "model load failed" : flight->err.c_str());
        return flight->status;
    }

    // Loader thread performs filesystem stat and heavy weight/shader initialization
    // outside g_load_model so cached models and other models can proceed concurrently.
    int resultStatus = SrError::NotModel;
    std::string resultErr;
    std::shared_ptr<const SuperResolution> loadedModel;

    struct FlightFinisher
    {
        int modelKey;
        uint64_t loadEpoch;
        std::shared_ptr<InflightModelLoad> flight;
        int& status;
        std::string& err;
        std::shared_ptr<const SuperResolution>& model;
        bool finalized;

        FlightFinisher(
            int modelKey_,
            uint64_t loadEpoch_,
            const std::shared_ptr<InflightModelLoad>& flight_,
            int& status_,
            std::string& err_,
            std::shared_ptr<const SuperResolution>& model_)
            : modelKey(modelKey_)
            , loadEpoch(loadEpoch_)
            , flight(flight_)
            , status(status_)
            , err(err_)
            , model(model_)
            , finalized(false)
        {
        }

        void finalize()
        {
            if (finalized)
                return;

            // Phase A: detach from InflightLoads and attempt cache publication.
            // Any allocation failure in insert_shared_model is caught so waiters
            // are ALWAYS notified in Phase B below.
            {
                std::lock_guard<std::mutex> gLock(g_load_model);
                const std::pair<int, uint64_t> fk(modelKey, loadEpoch);
                auto it = InflightLoads.find(fk);
                if (it != InflightLoads.end() && it->second == flight)
                {
                    InflightLoads.erase(it);
                }

                if (status == 1 && model)
                {
                    if (!sr_is_init_set())
                    {
                        model.reset();
                        status = SrError::NotModel;
                        err = "sr_vulkan already stop";
                    }
                    else if (modelKey < 0 || modelKey >= static_cast<int>(RegisteredModels.size()) || RegisteredModels[modelKey].isRemoved)
                    {
                        model.reset();
                        status = SrError::NotModel;
                        err = "invalid model index";
                    }
                    else if (loadEpoch == g_model_epoch)
                    {
#if SR_HAS_EXCEPTIONS
                        try
                        {
                            insert_shared_model(modelKey, model);
                        }
                        catch (...)
                        {
                            // Keep loaded model usable for this request without leaving
                            // waiters hung if cache bookkeeping hits OOM.
                        }
#else
                        insert_shared_model(modelKey, model);
#endif
                    }
                }
            }

            // Phase B: allocation-free completion & wakeup.
            // Mark finalized only AFTER flight->done is written.
            {
                std::lock_guard<std::mutex> fLock(flight->mtx);
                flight->status = status;
                flight->err = std::move(err);
                flight->model = model;
                flight->done = true;
                finalized = true;
            }
            flight->cv.notify_all();
        }

        ~FlightFinisher()
        {
            if (!finalized)
            {
                // Best-effort detach from InflightLoads and guaranteed allocation-free wakeup.
                {
                    std::lock_guard<std::mutex> gLock(g_load_model);
                    const std::pair<int, uint64_t> fk(modelKey, loadEpoch);
                    auto it = InflightLoads.find(fk);
                    if (it != InflightLoads.end() && it->second == flight)
                    {
                        InflightLoads.erase(it);
                    }
                }
                {
                    std::lock_guard<std::mutex> fLock(flight->mtx);
                    flight->status = (status == 1) ? SrError::NotModel : status;
                    flight->err.clear();
                    flight->model.reset();
                    flight->done = true;
                    finalized = true;
                }
                flight->cv.notify_all();
            }
        }
    } finisher(modelKey, loadEpoch, flight, resultStatus, resultErr, loadedModel);

    int threadId = ltp ? ltp->thread_id : -1;
    sr_printf(stdout, "[SR_VULKAN] thread:%d, load model %s (file:%s, dir:%s, engine:%s, scale:%d, noise:%d), index:%d\n",
        threadId, info.name.c_str(), info.fileName.c_str(), info.modelDir.c_str(),
        sr_engine_to_string(info.engine), info.scale, info.noise, modelKey);

    int gpuId = sr_get_runtime_gpu_id();
    int numThreads = sr_get_runtime_num_threads();

    if (gpuId == -1 && !sr_engine_supports_cpu(info.engine))
    {
#if _WIN32
        sr_printf(stderr, L"[SR_VULKAN] selected engine does not support cpu mode \n");
#else
        sr_printf(stderr, "[SR_VULKAN] selected engine does not support cpu mode \n");
#endif
        resultErr = "selected engine does not support cpu mode";
        resultStatus = SrError::NotSupport;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "selected engine does not support cpu mode" : flight->err.c_str());
        return resultStatus;
    }

#if _WIN32
    struct _stat buffer;
    if (_wstat(paramPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, L"[SR_VULKAN] thread:%d, not found path %ls\n", threadId, paramPath.c_str());
        resultErr = "model param file not found";
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "model param file not found" : flight->err.c_str());
        return resultStatus;
    }
    if (_wstat(binPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, L"[SR_VULKAN] thread:%d, not found path %ls\n", threadId, binPath.c_str());
        resultErr = "model bin file not found";
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "model bin file not found" : flight->err.c_str());
        return resultStatus;
    }
#else
    struct stat buffer;
    if (stat(paramPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, "[SR_VULKAN] thread:%d, not found path %s\n", threadId, paramPath.c_str());
        resultErr = "model param file not found";
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "model param file not found" : flight->err.c_str());
        return resultStatus;
    }
    if (stat(binPath.c_str(), &buffer) != 0)
    {
        sr_printf(stderr, "[SR_VULKAN] thread:%d, not found path %s\n", threadId, binPath.c_str());
        resultErr = "model bin file not found";
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "model bin file not found" : flight->err.c_str());
        return resultStatus;
    }
#endif

    uint32_t heap_budget = 4000;
    if (gpuId != -1)
    {
        const ncnn::VulkanDevice* dev = ncnn::get_gpu_device(gpuId);
        if (!dev)
        {
            resultErr = "failed to acquire Vulkan GPU device";
            resultStatus = SrError::NotModel;
            finisher.finalize();
            sr_set_error(flight->err.empty() ? "failed to acquire Vulkan GPU device" : flight->err.c_str());
            return resultStatus;
        }
        heap_budget = dev->get_heap_budget();
    }

    std::unique_ptr<SuperResolution> model = sr_create_engine(info.engine, gpuId, tta, numThreads, info.name.c_str(), syncgap);
    if (!model)
    {
        resultErr = "unsupported model engine";
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "unsupported model engine" : flight->err.c_str());
        return resultStatus;
    }

    model->scale = info.scale;
    model->noise = info.noise;
    model->prepadding = (info.prepadding >= 0) ? info.prepadding : model->default_prepadding();
    model->tilesize = model->default_tilesize(gpuId, heap_budget);

    if (model->load(paramPath, binPath) != 0)
    {
        resultErr = sr_diagnose_model_load_error(paramPath, binPath, gpuId != -1);
        sr_printf(stderr, "[SR_VULKAN] thread:%d, %s\n", threadId, resultErr.c_str());
        resultStatus = SrError::NotModel;
        finisher.finalize();
        sr_set_error(flight->err.empty() ? "model load failed" : flight->err.c_str());
        return resultStatus;
    }

    loadedModel.reset(model.release());
    resultStatus = 1;
    finisher.finalize();

    if (resultStatus == 1 && loadedModel)
    {
        outModel = loadedModel;
        return 1;
    }
    const std::string& finalErr = flight->err;
    sr_set_error(finalErr.empty() ? "model load failed" : finalErr.c_str());
    return resultStatus;
}
