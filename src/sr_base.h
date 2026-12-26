#ifndef SR_BASE_H
#define SR_BASE_H

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// ncnn
#include "net.h"
#include "gpu.h"
#include "layer.h"

static inline bool sr_is_16bit_mat(const ncnn::Mat& m)
{
    return (m.elempack == 3 || m.elempack == 4) && m.elemsize == static_cast<size_t>(m.elempack) * 2u;
}

static inline uint8_t sr_u16_to_u8(uint16_t v)
{
    return static_cast<uint8_t>((static_cast<uint32_t>(v) * 255u + 32767u) / 65535u);
}

static inline uint16_t sr_f255_to_u16(float v, float subtract_bias)
{
    float x = (v - subtract_bias) * (65535.0f / 255.0f);
    if (x <= 0.0f) return 0;
    if (x >= 65535.0f) return 65535;
    return static_cast<uint16_t>(x + 0.5f);
}

// Convert interleaved uint16 RGB/RGBA pixels to CHW float Mat in [0.0f, 255.0f]
static inline ncnn::Mat sr_from_pixels_16(const uint16_t* pixels, int channels, int w, int h)
{
    if (!pixels || w <= 0 || h <= 0 || (channels != 3 && channels != 4))
        return ncnn::Mat();
    ncnn::Mat m(w, h, channels);
    if (m.empty())
        return m;
    const float scale = 255.0f / 65535.0f;
    float* r = m.channel(0);
    float* g = m.channel(1);
    float* b = m.channel(2);
    float* a = (channels == 4) ? static_cast<float*>(m.channel(3)) : nullptr;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (channels == 4)
    {
        for (size_t i = 0; i < total; ++i)
        {
            const uint16_t* p = pixels + i * 4;
            r[i] = static_cast<float>(p[0]) * scale;
            g[i] = static_cast<float>(p[1]) * scale;
            b[i] = static_cast<float>(p[2]) * scale;
            a[i] = static_cast<float>(p[3]) * scale;
        }
    }
    else
    {
        for (size_t i = 0; i < total; ++i)
        {
            const uint16_t* p = pixels + i * 3;
            r[i] = static_cast<float>(p[0]) * scale;
            g[i] = static_cast<float>(p[1]) * scale;
            b[i] = static_cast<float>(p[2]) * scale;
        }
    }
    return m;
}

// Convert ROI of interleaved uint16 RGB/RGBA pixels to CHW float Mat in [0.0f, 255.0f]
static inline ncnn::Mat sr_from_pixels_roi_16(const uint16_t* pixels, int channels, int w, int h, int roix, int roiy, int roiw, int roih)
{
    if (!pixels || w <= 0 || h <= 0 || (channels != 3 && channels != 4) ||
        roix < 0 || roiy < 0 || roiw <= 0 || roih <= 0 ||
        roix > w - roiw || roiy > h - roih)
        return ncnn::Mat();
    ncnn::Mat m(roiw, roih, channels);
    if (m.empty())
        return m;
    const float scale = 255.0f / 65535.0f;
    float* r = m.channel(0);
    float* g = m.channel(1);
    float* b = m.channel(2);
    float* a = (channels == 4) ? static_cast<float*>(m.channel(3)) : nullptr;
    const size_t src_row_stride = static_cast<size_t>(w) * static_cast<size_t>(channels);
    for (int y = 0; y < roih; ++y)
    {
        const uint16_t* src_row = pixels + static_cast<size_t>(roiy + y) * src_row_stride + static_cast<size_t>(roix) * static_cast<size_t>(channels);
        const size_t dst_row_off = static_cast<size_t>(y) * static_cast<size_t>(roiw);
        if (channels == 4)
        {
            for (int x = 0; x < roiw; ++x)
            {
                const uint16_t* p = src_row + static_cast<size_t>(x) * 4;
                r[dst_row_off + x] = static_cast<float>(p[0]) * scale;
                g[dst_row_off + x] = static_cast<float>(p[1]) * scale;
                b[dst_row_off + x] = static_cast<float>(p[2]) * scale;
                a[dst_row_off + x] = static_cast<float>(p[3]) * scale;
            }
        }
        else
        {
            for (int x = 0; x < roiw; ++x)
            {
                const uint16_t* p = src_row + static_cast<size_t>(x) * 3;
                r[dst_row_off + x] = static_cast<float>(p[0]) * scale;
                g[dst_row_off + x] = static_cast<float>(p[1]) * scale;
                b[dst_row_off + x] = static_cast<float>(p[2]) * scale;
            }
        }
    }
    return m;
}

// Convert CHW float Mat (in [0.0f, 255.0f] + bias) to interleaved uint16 RGB/RGBA pixels
static inline void sr_to_pixels_16(const ncnn::Mat& m, uint16_t* dst, int channels, size_t dst_row_stride_elems, float rgb_bias, float alpha_bias)
{
    if (m.empty() || !dst || m.w <= 0 || m.h <= 0 || (channels != 3 && channels != 4) || m.c < channels)
        return;
    const int w = m.w;
    const int h = m.h;
    const float* r = m.channel(0);
    const float* g = m.channel(1);
    const float* b = m.channel(2);
    const float* a = (channels == 4) ? static_cast<const float*>(m.channel(3)) : nullptr;
    for (int y = 0; y < h; ++y)
    {
        uint16_t* dst_row = dst + static_cast<size_t>(y) * dst_row_stride_elems;
        const size_t src_off = static_cast<size_t>(y) * static_cast<size_t>(w);
        if (channels == 4)
        {
            for (int x = 0; x < w; ++x)
            {
                uint16_t* p = dst_row + static_cast<size_t>(x) * 4;
                p[0] = sr_f255_to_u16(r[src_off + x], rgb_bias);
                p[1] = sr_f255_to_u16(g[src_off + x], rgb_bias);
                p[2] = sr_f255_to_u16(b[src_off + x], rgb_bias);
                p[3] = sr_f255_to_u16(a[src_off + x], alpha_bias);
            }
        }
        else
        {
            for (int x = 0; x < w; ++x)
            {
                uint16_t* p = dst_row + static_cast<size_t>(x) * 3;
                p[0] = sr_f255_to_u16(r[src_off + x], rgb_bias);
                p[1] = sr_f255_to_u16(g[src_off + x], rgb_bias);
                p[2] = sr_f255_to_u16(b[src_off + x], rgb_bias);
            }
        }
    }
}

static inline void sr_to_pixels_16(const ncnn::Mat& m, uint16_t* dst, int channels, float rgb_bias, float alpha_bias)
{
    sr_to_pixels_16(m, dst, channels, static_cast<size_t>(m.w) * static_cast<size_t>(channels), rgb_bias, alpha_bias);
}

static inline void sr_cubic_weights(float fx, float* coeffs)
{
    const float A = -0.75f;
    const float fx0 = fx + 1.f;
    const float fx1 = fx;
    const float fx2 = 1.f - fx;
    coeffs[0] = A * fx0 * fx0 * fx0 - 5.f * A * fx0 * fx0 + 8.f * A * fx0 - 4.f * A;
    coeffs[1] = (A + 2.f) * fx1 * fx1 * fx1 - (A + 3.f) * fx1 * fx1 + 1.f;
    coeffs[2] = (A + 2.f) * fx2 * fx2 * fx2 - (A + 3.f) * fx2 * fx2 + 1.f;
    coeffs[3] = 1.f - coeffs[0] - coeffs[1] - coeffs[2];
}

// Seamless full-frame bicubic Alpha upscaling (matches ncnn Interp resize_type=3, align_corner=0).
// Operates in O(outw) scratch memory directly on interleaved RGBA8/RGBA16 buffers so Alpha is
// 100% invariant to tileSize across CPU/GPU, Normal/TTA, and all four SR engines.
static inline void sr_upscale_alpha_seamless(const ncnn::Mat& inimage, ncnn::Mat& outimage, int scale)
{
    if (inimage.empty() || outimage.empty() || !inimage.data || !outimage.data)
        return;
    if (inimage.elempack != 4 || outimage.elempack != 4 || scale <= 1)
        return;
    const int w = inimage.w;
    const int h = inimage.h;
    const int outw = outimage.w;
    const int outh = outimage.h;
    if (w <= 0 || h <= 0 || outw != w * scale || outh != h * scale)
        return;

    const bool is16 = sr_is_16bit_mat(inimage);
    if (is16 != sr_is_16bit_mat(outimage))
        return;

    const double invScaleX = static_cast<double>(w) / static_cast<double>(outw);
    const double invScaleY = static_cast<double>(h) / static_cast<double>(outh);

    std::vector<int> xidx(static_cast<size_t>(outw) * 4u);
    std::vector<float> xw(static_cast<size_t>(outw) * 4u);
    for (int dx = 0; dx < outw; ++dx)
    {
        const float fxAll = static_cast<float>((dx + 0.5) * invScaleX - 0.5);
        const int sx = static_cast<int>(std::floor(fxAll));
        const float fx = fxAll - static_cast<float>(sx);
        sr_cubic_weights(fx, &xw[static_cast<size_t>(dx) * 4u]);
        for (int k = 0; k < 4; ++k)
        {
            int ix = sx + k - 1;
            if (ix < 0) ix = 0;
            else if (ix >= w) ix = w - 1;
            xidx[static_cast<size_t>(dx) * 4u + static_cast<size_t>(k)] = ix;
        }
    }

    if (is16)
    {
        const uint16_t* src = static_cast<const uint16_t*>(inimage.data);
        uint16_t* dst = static_cast<uint16_t*>(outimage.data);
        const size_t srcStride = static_cast<size_t>(w) * 4u;
        const size_t dstStride = static_cast<size_t>(outw) * 4u;

        #pragma omp parallel for schedule(static) if(outh >= 64)
        for (int dy = 0; dy < outh; ++dy)
        {
            const float fyAll = static_cast<float>((dy + 0.5) * invScaleY - 0.5);
            const int sy = static_cast<int>(std::floor(fyAll));
            const float fy = fyAll - static_cast<float>(sy);
            float wy[4];
            sr_cubic_weights(fy, wy);
            const uint16_t* rows[4];
            for (int k = 0; k < 4; ++k)
            {
                int iy = sy + k - 1;
                if (iy < 0) iy = 0;
                else if (iy >= h) iy = h - 1;
                rows[k] = src + static_cast<size_t>(iy) * srcStride;
            }
            uint16_t* outRow = dst + static_cast<size_t>(dy) * dstStride;
            for (int dx = 0; dx < outw; ++dx)
            {
                const int* ix = &xidx[static_cast<size_t>(dx) * 4u];
                const float* wx = &xw[static_cast<size_t>(dx) * 4u];
                float acc = 0.f;
                for (int ky = 0; ky < 4; ++ky)
                {
                    const uint16_t* r = rows[ky];
                    const float hval =
                        static_cast<float>(r[static_cast<size_t>(ix[0]) * 4u + 3u]) * wx[0] +
                        static_cast<float>(r[static_cast<size_t>(ix[1]) * 4u + 3u]) * wx[1] +
                        static_cast<float>(r[static_cast<size_t>(ix[2]) * 4u + 3u]) * wx[2] +
                        static_cast<float>(r[static_cast<size_t>(ix[3]) * 4u + 3u]) * wx[3];
                    acc += hval * wy[ky];
                }
                if (!(acc > 0.f)) acc = 0.f;
                else if (acc > 65535.f) acc = 65535.f;
                outRow[static_cast<size_t>(dx) * 4u + 3u] = static_cast<uint16_t>(acc + 0.5f);
            }
        }
    }
    else
    {
        const unsigned char* src = static_cast<const unsigned char*>(inimage.data);
        unsigned char* dst = static_cast<unsigned char*>(outimage.data);
        const size_t srcStride = static_cast<size_t>(w) * 4u;
        const size_t dstStride = static_cast<size_t>(outw) * 4u;

        #pragma omp parallel for schedule(static) if(outh >= 64)
        for (int dy = 0; dy < outh; ++dy)
        {
            const float fyAll = static_cast<float>((dy + 0.5) * invScaleY - 0.5);
            const int sy = static_cast<int>(std::floor(fyAll));
            const float fy = fyAll - static_cast<float>(sy);
            float wy[4];
            sr_cubic_weights(fy, wy);
            const unsigned char* rows[4];
            for (int k = 0; k < 4; ++k)
            {
                int iy = sy + k - 1;
                if (iy < 0) iy = 0;
                else if (iy >= h) iy = h - 1;
                rows[k] = src + static_cast<size_t>(iy) * srcStride;
            }
            unsigned char* outRow = dst + static_cast<size_t>(dy) * dstStride;
            for (int dx = 0; dx < outw; ++dx)
            {
                const int* ix = &xidx[static_cast<size_t>(dx) * 4u];
                const float* wx = &xw[static_cast<size_t>(dx) * 4u];
                float acc = 0.f;
                for (int ky = 0; ky < 4; ++ky)
                {
                    const unsigned char* r = rows[ky];
                    const float hval =
                        static_cast<float>(r[static_cast<size_t>(ix[0]) * 4u + 3u]) * wx[0] +
                        static_cast<float>(r[static_cast<size_t>(ix[1]) * 4u + 3u]) * wx[1] +
                        static_cast<float>(r[static_cast<size_t>(ix[2]) * 4u + 3u]) * wx[2] +
                        static_cast<float>(r[static_cast<size_t>(ix[3]) * 4u + 3u]) * wx[3];
                    acc += hval * wy[ky];
                }
                if (!(acc > 0.f)) acc = 0.f;
                else if (acc > 255.f) acc = 255.f;
                outRow[static_cast<size_t>(dx) * 4u + 3u] = static_cast<unsigned char>(acc + 0.5f);
            }
        }
    }
}

enum class SrEngine
{
    Waifu2x = 0,
    RealCUGAN = 1,
    RealSR = 2,
    RealESRGAN = 3,
};

#if _WIN32
typedef std::wstring SrPath;
#else
typedef std::string SrPath;
#endif

enum SrProcessError : int
{
    SR_PROC_OK = 0,
    SR_PROC_ERR_GENERIC = -1,
    SR_PROC_ERR_OOM = -2,
    SR_PROC_ERR_VK_SUBMIT = -3,
    SR_PROC_ERR_VK_DEVICE_LOST = -4,
    SR_PROC_ERR_VK_OUT_OF_HOST_MEMORY = -5,
    SR_PROC_ERR_EXTRACT = -6,
};

static inline int sr_classify_vk_error(const ncnn::VulkanDevice* vkdev, int stage_err)
{
    if (vkdev && stage_err == SR_PROC_ERR_VK_SUBMIT)
    {
        // Do not call vkDeviceWaitIdle() here: Vulkan requires host external
        // synchronization on all VkQueues of the VkDevice, which is violated
        // under concurrent inference threads.
        if (vkdev->get_heap_budget() == 0)
            return SR_PROC_ERR_OOM;
    }
    return stage_err;
}

ncnn::Mutex& sr_spirv_compile_mutex();

static inline int sr_find_blob_index(
    const std::vector<const char*>& names,
    const std::vector<int>& indexes,
    const char* preferred)
{
    const size_t n = names.size() < indexes.size() ? names.size() : indexes.size();
    for (size_t i = 0; i < n; ++i)
    {
        if (names[i] && preferred && std::strcmp(names[i], preferred) == 0)
            return indexes[i];
    }
    return indexes.empty() ? -1 : indexes[0];
}

static inline void sr_apply_vk_workarounds(const ncnn::VulkanDevice* vkdev, ncnn::Option& opt)
{
    if (vkdev && vkdev->info.vendor_id() == 0x1002)
    {
        // AMD Windows Vulkan drivers (e.g. Polaris/RX550) can corrupt LDS shared memory
        // during cross-process compute preemption on large-kernel SGEMM convolutions,
        // silently producing NaN/black output with VK_SUCCESS.
        opt.use_shader_local_memory = false;
    }
}

static inline int sr_safe_border_type(int w, int h, int pad_top, int pad_bottom, int pad_left, int pad_right)
{
    return (w > std::max(pad_left, pad_right) && h > std::max(pad_top, pad_bottom))
        ? ncnn::BORDER_REFLECT
        : ncnn::BORDER_REPLICATE;
}

static inline bool sr_validate_process_io(
    const ncnn::Mat& inimage,
    const ncnn::Mat& outimage,
    int scale,
    int& effective_tilesize,
    int default_tilesize)
{
    if (inimage.empty() || !inimage.data || inimage.w <= 0 || inimage.h <= 0)
        return false;
    if (inimage.elempack != 3 && inimage.elempack != 4)
        return false;
    const size_t elem8 = static_cast<size_t>(inimage.elempack);
    const size_t elem16 = elem8 * 2u;
    if (inimage.elemsize != elem8 && inimage.elemsize != elem16)
        return false;
    if (scale < 1 || scale > 4)
        return false;
    const int64_t expected_w = static_cast<int64_t>(inimage.w) * static_cast<int64_t>(scale);
    const int64_t expected_h = static_cast<int64_t>(inimage.h) * static_cast<int64_t>(scale);
    if (expected_w <= 0 || expected_h <= 0 || expected_w > INT_MAX || expected_h > INT_MAX)
        return false;
    if (outimage.empty() || !outimage.data ||
        outimage.w != static_cast<int>(expected_w) || outimage.h != static_cast<int>(expected_h) ||
        outimage.elempack != inimage.elempack || outimage.elemsize != inimage.elemsize)
        return false;
    if (effective_tilesize <= 0)
        effective_tilesize = default_tilesize;
    if (effective_tilesize <= 0)
        effective_tilesize = 200;
    const int max_side = std::max(inimage.w, inimage.h);
    if (effective_tilesize > max_side)
        effective_tilesize = max_side;
    if (effective_tilesize > 65536)
        effective_tilesize = 65536;
    return true;
}

static inline int sr_check_extract_ret(const ncnn::VulkanDevice* vkdev, int ret, bool empty)
{
    if (ret == 0 && !empty)
        return SR_PROC_OK;
    int stage_err = (ret == -100 || (ret == 0 && empty))
        ? SR_PROC_ERR_OOM
        : ((ret == -1 && vkdev) ? SR_PROC_ERR_VK_SUBMIT : SR_PROC_ERR_EXTRACT);
    return vkdev ? sr_classify_vk_error(vkdev, stage_err) : stage_err;
}

#define SR_CHECK_EXTRACT(vkdev, expr, out_mat)                                    \
    do                                                                            \
    {                                                                             \
        int _sr_ret = (expr);                                                     \
        int _sr_err = sr_check_extract_ret((vkdev), _sr_ret, (out_mat).empty());  \
        if (_sr_err != 0)                                                         \
            return _sr_err;                                                       \
    } while (0)

static inline std::string sr_format_process_error(int proc_err, int gpu_id)
{
    switch (proc_err)
    {
    case SR_PROC_ERR_VK_DEVICE_LOST:
        return "inference failed: VK_ERROR_DEVICE_LOST (GPU device lost or TDR timeout; recreate GPU instance or switch to CPU)";
    case SR_PROC_ERR_OOM:
        if (gpu_id >= 0)
        {
            const ncnn::VulkanDevice* dev = ncnn::get_gpu_device(gpu_id);
            if (dev)
            {
                uint32_t budget_mb = dev->get_heap_budget();
                return "inference failed: VK_ERROR_OUT_OF_DEVICE_MEMORY (available heap budget: " + std::to_string(budget_mb) + " MB)";
            }
            return "inference failed: VK_ERROR_OUT_OF_DEVICE_MEMORY";
        }
        return "inference failed: out of memory (CPU)";
    case SR_PROC_ERR_VK_OUT_OF_HOST_MEMORY:
        return "inference failed: VK_ERROR_OUT_OF_HOST_MEMORY";
    case SR_PROC_ERR_VK_SUBMIT:
        return "inference failed: Vulkan queue submit/wait failed";
    case SR_PROC_ERR_EXTRACT:
        return "inference failed: model forward/extract error";
    default:
        return "inference failed (device out of memory or compute error)";
    }
}

struct SrVkAllocatorGuard
{
    const ncnn::VulkanDevice* vkdev;
    ncnn::VkAllocator* blob;
    ncnn::VkAllocator* staging;
    bool clear_on_exit;
    SrVkAllocatorGuard(const ncnn::VulkanDevice* dev, ncnn::VkAllocator* b, ncnn::VkAllocator* s)
        : vkdev(dev), blob(b), staging(s), clear_on_exit(true) {}
    void commit() { clear_on_exit = false; }
    ~SrVkAllocatorGuard()
    {
        if (vkdev)
        {
            if (clear_on_exit)
            {
                if (blob)
                    blob->clear();
                if (staging)
                    staging->clear();
            }
            if (blob)
                vkdev->reclaim_blob_allocator(blob);
            if (staging)
                vkdev->reclaim_staging_allocator(staging);
        }
    }
    SrVkAllocatorGuard(const SrVkAllocatorGuard&) = delete;
    SrVkAllocatorGuard& operator=(const SrVkAllocatorGuard&) = delete;
};

class SuperResolution
{
public:
    virtual ~SuperResolution() = default;
    virtual int load(const SrPath& parampath, const SrPath& modelpath) = 0;
    virtual int process(const ncnn::Mat& inimage, ncnn::Mat& outimage, int tileSize = 0, bool tta_mode = false) const { return -1; }
    virtual bool supports_cpu() const { return true; }
    virtual int default_prepadding() const { return 10; }
    virtual int default_tilesize(int gpuid, uint32_t heap_budget) const { (void)gpuid; (void)heap_budget; return 200; }

public:
    int noise = -1;
    int scale = 2;
    int tilesize = 0;
    int prepadding = 0;
    std::string mode_name;
};

#endif // SR_BASE_H
