#ifndef SR_MAIN_H
#define SR_MAIN_H
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#define SR_HAS_EXCEPTIONS 1
#else
#define SR_HAS_EXCEPTIONS 0
#endif
#include <stdio.h>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <algorithm>
#include <queue>
#include <vector>
#include <clocale>
#include <wchar.h>
#include <set>
#include "cpu.h"
#include "gpu.h"
#include "platform.h"
#if _WIN32
    #include <comutil.h> 
    #pragma comment(lib, "comsuppw.lib")
#endif
#include "waifu2x.h"
#include "realcugan.h"
#include "realesrgan.h"
#include "realsr.h"
#include <time.h>
#if defined(__ANDROID__) && defined(__ANDROID_API__) && (__ANDROID_API__ < 29)
#ifndef TIME_UTC
#define TIME_UTC 1
#endif
static inline int timespec_get(struct timespec* ts, int base)
{
    if (base == TIME_UTC && clock_gettime(CLOCK_REALTIME, ts) == 0)
        return base;
    return 0;
}
#endif
#include <sys/stat.h>
#include <atomic>
#include <thread>

#if _WIN32
typedef wchar_t SrChar;
#else
typedef char SrChar;
#endif

extern std::atomic<bool> IsExitFlag;

enum class SrLifecycleState : int
{
    UNINIT = 0,
    INITED = 1,
    READY = 2,
    STOPPING = 3,
};

enum SrError {
    NotModel = -20,
    NotSupport = -30
};

static constexpr uint64_t SR_DEFAULT_MAX_DECODE_PIXELS = 256ULL * 1024ULL * 1024ULL;
static constexpr uint64_t SR_MAX_DECODE_DIM = 65536ULL;
static constexpr uint64_t SR_MAX_BATCH_DECODE_BYTES = 2ULL * 1024ULL * 1024ULL * 1024ULL;
static constexpr uint64_t SR_MAX_BATCH_DECODE_FRAMES = 10000ULL;
static constexpr uint64_t SR_MAX_RESIZE_WORK_BYTES = 512ULL * 1024ULL * 1024ULL;

int sr_set_max_decode_pixels(uint64_t maxPixels);
uint64_t sr_get_max_decode_pixels();

static inline void sr_ascii_tolower(std::string& s)
{
    for (size_t i = 0; i < s.size(); ++i)
    {
        unsigned char ch = static_cast<unsigned char>(s[i]);
        if (ch >= 'A' && ch <= 'Z')
            s[i] = static_cast<char>(ch + ('a' - 'A'));
    }
}

static inline int sr_clamp_u32_to_int(uint32_t v)
{
    return (v > static_cast<uint32_t>(INT_MAX)) ? INT_MAX : static_cast<int>(v);
}

static inline int sr_safe_duration_ms(double ms)
{
    if (!(ms > 0.0))
        return 0;
    if (ms >= static_cast<double>(INT_MAX))
        return INT_MAX;
    return static_cast<int>(ms + 0.5);
}

static inline bool sr_check_resize_work_mem(int inW, int inH, int outW, int outH, int channels, std::string& err, std::string& errCode)
{
    if (inW <= 0 || inH <= 0 || outW <= 0 || outH <= 0 || channels <= 0)
    {
        err = "invalid resize dimensions";
        errCode = "invalid_arg";
        return false;
    }
    const double scaleY = (inH > outH) ? (static_cast<double>(inH) / static_cast<double>(outH)) : 1.0;
    const double ringEntries = static_cast<double>(static_cast<uint64_t>(4.0 * scaleY) + 16ULL);
    const double estRingBytes = static_cast<double>(outW) * static_cast<double>(channels) * ringEntries * 4.0;
    const double scaleX = (inW > outW) ? (static_cast<double>(inW) / static_cast<double>(outW)) : 1.0;
    const double estCoeffBytes = (static_cast<double>(outW) * (4.0 * scaleX + 16.0) + static_cast<double>(outH) * (4.0 * scaleY + 16.0)) * 4.0;
    if (!(estRingBytes >= 0.0) || !(estCoeffBytes >= 0.0) ||
        estRingBytes + estCoeffBytes > static_cast<double>(SR_MAX_RESIZE_WORK_BYTES))
    {
        err = "resize working memory exceeds safety limit";
        errCode = "oom";
        return false;
    }
    return true;
}

enum class SrDecodeCodec : uint8_t
{
    JXL = 0,
    AVIF = 1,
    WEBP = 2,
};

enum class SrPixFmt : uint8_t
{
    RGB = 0,
    RGBA = 1,
    BGRA = 2,
};

static inline int sr_get_decode_cpu_half()
{
    static const int kHalf = []() -> int {
        unsigned n = std::thread::hardware_concurrency();
        return (n >= 4u) ? static_cast<int>(n / 2u) : 1;
    }();
    return kHalf;
}

static inline int sr_calc_decode_threads(uint64_t width, uint64_t height, SrDecodeCodec codec)
{
    if (width == 0 || height == 0)
        return 1;
    const uint64_t pixels = (width <= UINT64_MAX / height) ? (width * height) : UINT64_MAX;
    const int cpuHalf = sr_get_decode_cpu_half();
    if (cpuHalf <= 1)
        return 1;

    switch (codec)
    {
    case SrDecodeCodec::JXL:
        if (pixels < 786432ULL) // < 0.79 MP (covers <= 768x768)
            return 1;
        if (pixels < 2000000ULL) // 720p / 1024x1024 .. <1080p
            return std::min(2, cpuHalf);
        return std::min(4, cpuHalf);

    case SrDecodeCodec::AVIF:
        if (pixels < 1000000ULL) // < 1.0 MP (covers <= 720p)
            return 1;
        if (pixels < 2000000ULL) // 1024x1024 .. <1080p
            return std::min(2, cpuHalf);
        return std::min(4, cpuHalf);

    case SrDecodeCodec::WEBP:
        return (pixels >= 2000000ULL) ? 2 : 1; // >= 1080p enables use_threads=1
    }
    return 1;
}

static inline int sr_calc_encode_threads(uint64_t width, uint64_t height, size_t frameCount, SrDecodeCodec codec)
{
    if (width == 0 || height == 0)
        return 1;
    const uint64_t pixels = (width <= UINT64_MAX / height) ? (width * height) : UINT64_MAX;
    const int cpuHalf = sr_get_decode_cpu_half();
    if (cpuHalf <= 1)
        return 1;

    switch (codec)
    {
    case SrDecodeCodec::JXL:
    case SrDecodeCodec::AVIF:
        if (pixels < 262144ULL && frameCount <= 1) // < 512x512 single frame stays single-threaded
            return 1;
        if (pixels < 1000000ULL) // 512x512 .. <1 MP
            return std::min(2, cpuHalf);
        return std::min(4, cpuHalf);

    case SrDecodeCodec::WEBP:
        return (pixels >= 1000000ULL) ? 2 : 1; // >= 1 MP enables config.thread_level = 1
    }
    return 1;
}

static inline bool sr_check_decode_dims(uint64_t w, uint64_t h, std::string& err, std::string& errCode)
{
    if (w == 0 || h == 0)
    {
        err = "invalid image dimensions";
        errCode = "io_error";
        return false;
    }
    const uint64_t maxPixels = sr_get_max_decode_pixels();
    if (w > SR_MAX_DECODE_DIM || h > SR_MAX_DECODE_DIM ||
        w > static_cast<uint64_t>(INT_MAX) || h > static_cast<uint64_t>(INT_MAX) ||
        (maxPixels > 0 && w > maxPixels / h))
    {
        err = "image dimensions exceed maximum decode limit";
        errCode = "oom";
        return false;
    }
    return true;
}

struct SrQueueLimits
{
    int maxTasks = 0;
    uint64_t maxBytes = 0;
    int inflightTasks = 0;
    uint64_t inflightBytes = 0;
};

struct SrQueueReservation
{
    size_t bytes = 0;
    bool active = false;
    explicit SrQueueReservation(size_t b);
    ~SrQueueReservation();
    void update_bytes(size_t newBytes);
    SrQueueReservation(const SrQueueReservation&) = delete;
    SrQueueReservation& operator=(const SrQueueReservation&) = delete;
};

class Task
{
public:
    int id = 0;

    void* fileDate = NULL;
    int fileSize = 0;
    int allFileSize = 0;
    std::string load_format;
    std::string save_format;
    std::string err;
    std::string err_code = "ok";
    bool isSuc = true;

    int callBack = 0;
    int modelIndex = 0;
    int requestedModelIndex = 0;
    bool hasRequestedModelIndex = false;
    int inWidth = 0;
    int inHeight = 0;
    int outWidth = 0;
    int outHeight = 0;
    bool isAnimated = false;
    unsigned long toW = 0;
    unsigned long toH = 0;
    float scale = 2;
    int tileSize = 0;
    int webp_quality = 80;
    int avif_quality = 75;
    int avif_speed = 6;
    int jpeg_quality = 85;
    int jxl_quality = 90;
    int gif_quality = 90;
    bool auto_transfom = true;
    int bitDepth = 8;
    int inBitDepth = 8;
    int loop_count = 0;
    bool first_frame_only = false;
    int decode_max_edge = 0;
    int decode_max_w = 0;
    int decode_max_h = 0;
    int orig_width = 0;
    int orig_height = 0;
    std::vector<uint8_t> iccProfile;

    double decode_tick = 0;
    double proc_tick = 0;
    double encode_tick = 0;
    double all_tick = 0;

    std::list<int> inFrame;
    std::list<ncnn::Mat *> inImage;
    std::list<ncnn::Mat *> outImage;

    void* out = 0;
    int outSize = 0;
    int allOutSize = 0;
    std::shared_ptr<SrQueueReservation> reservation;

    void update_decode_ms(struct timespec& start) {
        struct timespec end;
        timespec_get(&end, TIME_UTC);
        decode_tick = get_ms(end) - get_ms(start);
    }

    void update_proc_ms(struct timespec& start) {
        struct timespec end;
        timespec_get(&end, TIME_UTC);
        proc_tick = get_ms(end) - get_ms(start);
    }

    void update_encode_ms(struct timespec& start) {
        struct timespec end;
        timespec_get(&end, TIME_UTC);
        encode_tick = get_ms(end) - get_ms(start);
    }

    void update_all_ms() {
        all_tick = decode_tick + proc_tick + encode_tick;
    }

    double get_ms(struct timespec & ts) {
        return (double)((int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL) / 1000;
    }

    void clear_in_image()
    {
        for (std::list<ncnn::Mat*>::iterator in = this->inImage.begin(); in != this->inImage.end(); in++)
        {
            delete *in;
        }
        this->inImage.clear();
    }
    void clear_out_image()
    {
        for (std::list<ncnn::Mat*>::iterator in = this->outImage.begin(); in != this->outImage.end(); in++)
        {
           delete *in;
        }
        this->outImage.clear();
    }
    void clear_all()
    {
        if (this->fileDate)
        {
            free(this->fileDate);
            this->fileDate = NULL;
        }
        if (this->out)
        {
            free(this->out);
            this->out = NULL;
        }
        this->clear_in_image();
        this->clear_out_image();
        this->iccProfile.clear();
        this->reservation.reset();
    }
};

class TaskQueue
{
public:
    TaskQueue()
    {
    }

    void put(const Task& v)
    {
        {
            ScopedLock guard(lock);
            tasks.push(v);
        }
        condition.signal();
    }

    void put(Task&& v)
    {
        {
            ScopedLock guard(lock);
            tasks.push(std::move(v));
        }
        condition.signal();
    }

    // Returns 1 if a task was popped, 0 if non-blocking and empty, -1 if stopped.
    int get(Task& v, int timeout = 0)
    {
        bool signalAfter = false;
        {
            ScopedLock guard(lock);
            if (timeout == 0)
            {
                while (tasks.size() == 0 && !IsExitFlag && !fatalError)
                {
                    condition.wait(lock);
                }
            }
            else
            {
                if (IsExitFlag || fatalError)
                {
                    return -1;
                }
                if (tasks.size() == 0)
                {
                    signalAfter = true;
                }
            }
            if (!signalAfter)
            {
                if (IsExitFlag || (tasks.size() == 0 && fatalError))
                {
                    return -1;
                }
                v = std::move(tasks.front());
                tasks.pop();
            }
        }
        condition.signal();
        return signalAfter ? 0 : 1;
    }

    void clear()
    {
        {
            ScopedLock guard(lock);
            fatalError = false;
            while (!tasks.empty())
            {
                Task v = std::move(tasks.front());
                tasks.pop();
                if (v.fileDate) free(v.fileDate);
                v.fileDate = NULL;
                if (v.out) free(v.out);
                v.out = NULL;
                v.clear_in_image();
                v.clear_out_image();
            }
        }
        condition.signal();
    }

    void remove(std::set<int>& taskIds)
    {
        {
            ScopedLock guard(lock);
            std::set<int>::iterator ite2 = taskIds.end();
            std::queue<Task> newData;
            while (!tasks.empty())
            {
                Task v = std::move(tasks.front());
                tasks.pop();
                std::set<int>::iterator ite1 = taskIds.find(v.callBack);
                if (ite1 == ite2)
                {
                    newData.push(std::move(v));
                }
                else
                {
                    if (v.fileDate) free(v.fileDate);
                    v.fileDate = NULL;
                    if (v.out) free(v.out);
                    v.out = NULL;
                    v.clear_in_image();
                    v.clear_out_image();
                }
            }
            tasks.swap(newData);
        }
        condition.signal();
    }

    void broadcast()
    {
        ScopedLock guard(lock);
        condition.broadcast();
    }

    void fail_and_broadcast()
    {
        ScopedLock guard(lock);
        fatalError = true;
        condition.broadcast();
    }

    void reset_fatal()
    {
        ScopedLock guard(lock);
        fatalError = false;
    }

    bool has_fatal_error()
    {
        ScopedLock guard(lock);
        return fatalError;
    }

private:
    struct ScopedLock
    {
        ncnn::Mutex& m;
        explicit ScopedLock(ncnn::Mutex& mutex) : m(mutex) { m.lock(); }
        ~ScopedLock() { m.unlock(); }
        ScopedLock(const ScopedLock&) = delete;
        ScopedLock& operator=(const ScopedLock&) = delete;
    };

    ncnn::Mutex lock;
    ncnn::ConditionVariable condition;
    std::queue<Task> tasks;
    bool fatalError = false;
};


class LoadThreadParams
{
public:
    int thread_id = 0;

    LoadThreadParams() {

    }
};

struct SrTaskResult
{
    void* out = NULL;
    size_t outSize = 0;
    std::string format;
    std::string inFormat;
    int inWidth = 0;
    int inHeight = 0;
    int outWidth = 0;
    int outHeight = 0;
    int bitDepth = 0;
    int channels = 0;
    int modelIndex = 0;
    int requestedModelIndex = 0;
    bool isAnimated = false;
    int callBack = 0;
    double tick = 0;
    double decodeTick = 0;
    double procTick = 0;
    double encodeTick = 0;
    std::string err;
    std::string errorCode = "ok";
    bool isSuc = false;
};

struct SrDecodeRawResult
{
    void* data = NULL;
    size_t dataSize = 0;
    int width = 0;
    int height = 0;
    int channels = 0;
    std::string pixelFormat;
    int origWidth = 0;
    int origHeight = 0;
    int bitDepth = 0;
    int outBitDepth = 0;
    bool hasAlpha = false;
    std::string format;
    bool isAnimated = false;
    std::string err;
    std::string errorCode = "ok";
    bool isSuc = false;
};

struct SrProbeResult
{
    std::string format;
    int width = 0;
    int height = 0;
    int origWidth = 0;
    int origHeight = 0;
    bool isAnimated = false;
    int frameCount = 0;
    bool hasAlpha = false;
    int bitDepth = 0;
    int loopCount = 0;
    int orientation = 1;
    bool hasDisposePrev = false;
    std::string err;
    std::string errorCode = "ok";
    bool isSuc = false;
};

int sr_addData(const unsigned char* data, unsigned int size, int callBack, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize, int qualityOverride = -1);
int sr_getData(void*& out, unsigned long& outSize, double& tick, int& callBack, char *, unsigned int timeout);
int sr_getData2(SrTaskResult& result, unsigned int timeout = 10);
int sr_process(const unsigned char* data, unsigned int size, int modelIndex, const char* format, unsigned long toW, unsigned long toH, float scale, int tileSize, SrTaskResult& result, int qualityOverride = -1);
int sr_process_raw(const unsigned char* data, size_t size, int width, int height, int channels, int bitDepth, int modelIndex, unsigned long toW, unsigned long toH, float scale, int tileSize, SrTaskResult& result);
int sr_convert(const unsigned char* data, unsigned int size, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride = -1, int qualityOverride = -1);
int sr_convert_slices(const unsigned char* data, unsigned int size, const std::vector<int>& order, int reverseNum, const char* axis, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride = 0, int qualityOverride = -1);
int sr_decode_raw(const unsigned char* data, unsigned int size, int maxEdge, int autoTransformOverride, SrDecodeRawResult& result, int maxWidth = 0, int maxHeight = 0, const char* pixelFormat = "auto", int bitDepth = 8);
int sr_probe(const unsigned char* data, unsigned int size, int autoTransformOverride, SrProbeResult& result);
SrLifecycleState sr_get_lifecycle_state();
bool sr_is_init();
bool sr_is_init_set();
int sr_get_gpu_info(std::vector<std::string>& outNames);
int sr_get_gpu_core_num(int gpuId);
int sr_get_cpu_core_num();
int sr_init();
int sr_set_thread_num(int decodeThreadNum, int procThreadNum, int encodeThreadNum);
int sr_init_set(int gpuId2, int threadNum);
int sr_init_path(const SrChar*);
int sr_init_default_path(const SrChar*);
int sr_get_path_size();
int sr_stop(bool wait = false);
int sr_clear();
int sr_set_debug(bool);
int sr_set_webp_quality(int);
int sr_set_avif_quality(int);
int sr_set_avif_speed(int);
int sr_set_jpeg_quality(int);
int sr_set_jxl_quality(int);
int sr_set_gif_quality(int);
int sr_set_auto_transform(bool);
int sr_set_realcugan_syncgap(int);
int sr_set_model_cache_size(int);
int sr_get_model_cache_size();
int sr_set_queue_limits(int maxTasks, uint64_t maxBytes);
void sr_get_queue_limits(SrQueueLimits& out);
int sr_printf(void* p, const char* fmt, ...);
int sr_printf(void* p, const wchar_t* fmt, ...);
int sr_remove_wait(std::set<int>&);
int sr_remove(std::set<int>&);
void sr_set_error(const char* err);
std::string sr_get_error();
void signal_handler(int signum);
struct SrHeightModelRule
{
    int maxHeight; // <= 0 means fallback (unbounded upper range)
    int targetModelIndex;
};

struct SrModelInfo
{
    int index = 0;
    std::string name;
    std::string modelDir;
    std::string fileName;
    SrEngine engine = SrEngine::RealESRGAN;
    int scale = 4;
    int noise = -1;
    int prepadding = -1;
    bool isBuiltin = false;
    bool isRemoved = false;
    std::vector<SrHeightModelRule> heightRules;
    int colorTargetModelIndex = -1;
    int grayTargetModelIndex = -1;
};

const char* sr_engine_to_string(SrEngine engine);
bool sr_parse_engine(const char* engineStr, SrEngine& outEngine);
void sr_init_builtin_models();
int sr_register_model(
    const char* modelName,
    const char* modelDir,
    int scale,
    int prepadding = -1,
    SrEngine engine = SrEngine::RealESRGAN,
    int noise = -1,
    const char* fileName = NULL,
    bool isBuiltin = false);
int sr_unregister_model(int modelIndex);
std::vector<SrModelInfo> sr_get_model_list();
std::string sr_get_model_name(int initModel);
int sr_resolve_model_index(int initModel, int inHeight, bool isGrayscale = false);
int sr_check_init_model(int initModel, LoadThreadParams* ltp, std::shared_ptr<const SuperResolution>& outModel);

class WriteData
{
public:
    size_t capacity = 0;
    size_t writeSize = 0;
    void *data = NULL;
    bool failed = false;
    WriteData(int h, int w, int n)
    {
        if (h <= 0 || w <= 0 || n <= 0)
        {
            failed = true;
            return;
        }
        size_t row_stride = ((static_cast<size_t>(w) * static_cast<size_t>(n) + 3) / 4) * 4;
        if (row_stride > 0 && static_cast<size_t>(h) > (SIZE_MAX - 118) / row_stride)
        {
            failed = true;
            return;
        }
        capacity = 54 + row_stride * static_cast<size_t>(h) + 64;
        data = malloc(capacity);
        if (!data)
        {
            capacity = 0;
            failed = true;
        }
    }
    void* detach()
    {
        void* p = data;
        data = NULL;
        capacity = 0;
        return p;
    }
    ~WriteData()
    {
        if (data)
            free(data);
        data = NULL;
    }
};

#endif // SR_MAIN_H