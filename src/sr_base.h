#ifndef SR_BASE_H
#define SR_BASE_H

#include <cstdint>
#include <cstring>
#include <string>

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
    (void)h;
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
