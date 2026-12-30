#ifndef SR_CMS_H
#define SR_CMS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "common_image.h"

#ifdef SR_ENABLE_CODEC_JXL

#ifndef JXL_STATIC_DEFINE
#define JXL_STATIC_DEFINE
#endif
#ifndef JXL_CMS_STATIC_DEFINE
#define JXL_CMS_STATIC_DEFINE
#endif
#include <jxl/cms.h>
#include <jxl/color_encoding.h>

// Compact sRGB v2 ICC profile (456 bytes, CC0 Public Domain, from libjxl Compact-ICC-Profiles sRGB-v2-micro.icc)
static const uint8_t kSrSrgbMicroIcc[456] = {
    0x00, 0x00, 0x01, 0xc8, 0x6c, 0x63, 0x6d, 0x73, 0x02, 0x10, 0x00, 0x00, 0x6d, 0x6e, 0x74, 0x72,
    0x52, 0x47, 0x42, 0x20, 0x58, 0x59, 0x5a, 0x20, 0x07, 0xe2, 0x00, 0x03, 0x00, 0x14, 0x00, 0x09,
    0x00, 0x0e, 0x00, 0x1d, 0x61, 0x63, 0x73, 0x70, 0x4d, 0x53, 0x46, 0x54, 0x00, 0x00, 0x00, 0x00,
    0x73, 0x61, 0x77, 0x73, 0x63, 0x74, 0x72, 0x6c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf6, 0xd6, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0xd3, 0x2d,
    0x68, 0x61, 0x6e, 0x64, 0x9d, 0x91, 0x00, 0x3d, 0x40, 0x80, 0xb0, 0x3d, 0x40, 0x74, 0x2c, 0x81,
    0x9e, 0xa5, 0x22, 0x8e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x09, 0x64, 0x65, 0x73, 0x63, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x5f,
    0x63, 0x70, 0x72, 0x74, 0x00, 0x00, 0x01, 0x0c, 0x00, 0x00, 0x00, 0x0c, 0x77, 0x74, 0x70, 0x74,
    0x00, 0x00, 0x01, 0x18, 0x00, 0x00, 0x00, 0x14, 0x72, 0x58, 0x59, 0x5a, 0x00, 0x00, 0x01, 0x2c,
    0x00, 0x00, 0x00, 0x14, 0x67, 0x58, 0x59, 0x5a, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00, 0x00, 0x14,
    0x62, 0x58, 0x59, 0x5a, 0x00, 0x00, 0x01, 0x54, 0x00, 0x00, 0x00, 0x14, 0x72, 0x54, 0x52, 0x43,
    0x00, 0x00, 0x01, 0x68, 0x00, 0x00, 0x00, 0x60, 0x67, 0x54, 0x52, 0x43, 0x00, 0x00, 0x01, 0x68,
    0x00, 0x00, 0x00, 0x60, 0x62, 0x54, 0x52, 0x43, 0x00, 0x00, 0x01, 0x68, 0x00, 0x00, 0x00, 0x60,
    0x64, 0x65, 0x73, 0x63, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x75, 0x52, 0x47, 0x42,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x74, 0x65, 0x78, 0x74,
    0x00, 0x00, 0x00, 0x00, 0x43, 0x43, 0x30, 0x00, 0x58, 0x59, 0x5a, 0x20, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xf3, 0x54, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x16, 0xc9, 0x58, 0x59, 0x5a, 0x20,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x6f, 0xa0, 0x00, 0x00, 0x38, 0xf2, 0x00, 0x00, 0x03, 0x8f,
    0x58, 0x59, 0x5a, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x62, 0x96, 0x00, 0x00, 0xb7, 0x89,
    0x00, 0x00, 0x18, 0xda, 0x58, 0x59, 0x5a, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x24, 0xa0,
    0x00, 0x00, 0x0f, 0x85, 0x00, 0x00, 0xb6, 0xc4, 0x63, 0x75, 0x72, 0x76, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x2a, 0x00, 0x00, 0x00, 0x7c, 0x00, 0xf8, 0x01, 0x9c, 0x02, 0x75, 0x03, 0x83,
    0x04, 0xc9, 0x06, 0x4e, 0x08, 0x12, 0x0a, 0x18, 0x0c, 0x62, 0x0e, 0xf4, 0x11, 0xcf, 0x14, 0xf6,
    0x18, 0x6a, 0x1c, 0x2e, 0x20, 0x43, 0x24, 0xac, 0x29, 0x6a, 0x2e, 0x7e, 0x33, 0xeb, 0x39, 0xb3,
    0x3f, 0xd6, 0x46, 0x57, 0x4d, 0x36, 0x54, 0x76, 0x5c, 0x17, 0x64, 0x1d, 0x6c, 0x86, 0x75, 0x56,
    0x7e, 0x8d, 0x88, 0x2c, 0x92, 0x36, 0x9c, 0xab, 0xa7, 0x8c, 0xb2, 0xdb, 0xbe, 0x99, 0xca, 0xc7,
    0xd7, 0x65, 0xe4, 0x77, 0xf1, 0xf9, 0xff, 0xff,
};

// Reusable ICC -> sRGB converter using libjxl's built-in skcms backend (JxlGetDefaultCms).
// Owns a copy of the ICC profile bytes so skcms raw pointers remain valid until destroy().
class SrIccToSrgbConverter
{
public:
    static constexpr size_t kChunkPixels = 1024;

    SrIccToSrgbConverter() = default;
    ~SrIccToSrgbConverter()
    {
        reset();
    }

    SrIccToSrgbConverter(const SrIccToSrgbConverter&) = delete;
    SrIccToSrgbConverter& operator=(const SrIccToSrgbConverter&) = delete;

    void reset()
    {
        // IMPORTANT: destroy CMS context BEFORE freeing iccStorage_ (skcms holds raw pointers into ICC bytes).
        if (ctx_ && cms_ && cms_->destroy)
        {
            cms_->destroy(ctx_);
        }
        ctx_ = nullptr;
        srcBuf_ = nullptr;
        dstBuf_ = nullptr;
        cms_ = nullptr;
        std::vector<uint8_t>().swap(iccStorage_);
    }

    bool isActive() const
    {
        return ctx_ != nullptr;
    }

    // Returns true if a non-sRGB RGB ICC transform was initialized and is active.
    // Returns false (zero overhead on subsequent frames) if ICC is invalid, CMYK, or already standard sRGB.
    bool init(const uint8_t* iccData, size_t iccSize, size_t maxPixelsHint = kChunkPixels)
    {
        reset();
        if (!sr_is_valid_rgb_icc(iccData, iccSize))
            return false;

        const JxlCmsInterface* cms = JxlGetDefaultCms();
        if (!cms || !cms->init || !cms->get_src_buf || !cms->get_dst_buf || !cms->run || !cms->destroy)
            return false;

        JxlColorEncoding srcCe;
        std::memset(&srcCe, 0, sizeof(srcCe));
        JXL_BOOL isCmyk = JXL_FALSE;
        if (cms->set_fields_from_icc &&
            cms->set_fields_from_icc(cms->set_fields_data, iccData, iccSize, &srcCe, &isCmyk))
        {
            if (isCmyk == JXL_TRUE)
                return false;
            if (srcCe.color_space == JXL_COLOR_SPACE_RGB &&
                srcCe.white_point == JXL_WHITE_POINT_D65 &&
                srcCe.primaries == JXL_PRIMARIES_SRGB &&
                srcCe.transfer_function == JXL_TRANSFER_FUNCTION_SRGB)
            {
                return false; // Already standard sRGB
            }
        }

        // Persist ICC bytes inside this converter so skcms pointers remain valid across frames.
        iccStorage_.assign(iccData, iccData + iccSize);

        JxlColorProfile inProf;
        std::memset(&inProf, 0, sizeof(inProf));
        inProf.icc.data = iccStorage_.data();
        inProf.icc.size = iccStorage_.size();
        inProf.color_encoding = srcCe;
        inProf.num_channels = 3;

        JxlColorProfile outProf;
        std::memset(&outProf, 0, sizeof(outProf));
        outProf.icc.data = kSrSrgbMicroIcc;
        outProf.icc.size = sizeof(kSrSrgbMicroIcc);
        outProf.color_encoding.color_space = JXL_COLOR_SPACE_RGB;
        outProf.color_encoding.white_point = JXL_WHITE_POINT_D65;
        outProf.color_encoding.primaries = JXL_PRIMARIES_SRGB;
        outProf.color_encoding.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
        outProf.color_encoding.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
        outProf.num_channels = 3;

        const size_t chunkCap = (maxPixelsHint > 0 && maxPixelsHint < kChunkPixels) ? maxPixelsHint : kChunkPixels;
        void* ctx = cms->init(cms->init_data, 1, chunkCap, &inProf, &outProf, 255.0f);
        if (!ctx)
        {
            std::vector<uint8_t>().swap(iccStorage_);
            return false;
        }

        float* srcBuf = cms->get_src_buf(ctx, 0);
        float* dstBuf = cms->get_dst_buf(ctx, 0);
        if (!srcBuf || !dstBuf)
        {
            cms->destroy(ctx);
            std::vector<uint8_t>().swap(iccStorage_);
            return false;
        }

        cms_ = cms;
        ctx_ = ctx;
        srcBuf_ = srcBuf;
        dstBuf_ = dstBuf;
        chunkCap_ = chunkCap;
        return true;
    }

    bool convertInPlace(uint8_t* pixels, int width, int height, int channels, bool isBgr = false) const
    {
        if (!ctx_ || !pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4))
            return false;

        const size_t totalPixels = static_cast<size_t>(width) * static_cast<size_t>(height);
        const float inv255 = 1.0f / 255.0f;
        const int idxR = isBgr ? 2 : 0;
        const int idxB = isBgr ? 0 : 2;
        size_t offset = 0;

        while (offset < totalPixels)
        {
            const size_t n = std::min<size_t>(chunkCap_, totalPixels - offset);
            uint8_t* p = pixels + offset * static_cast<size_t>(channels);
            for (size_t i = 0; i < n; ++i)
            {
                const uint8_t* px = p + i * static_cast<size_t>(channels);
                srcBuf_[i * 3 + 0] = static_cast<float>(px[idxR]) * inv255;
                srcBuf_[i * 3 + 1] = static_cast<float>(px[1]) * inv255;
                srcBuf_[i * 3 + 2] = static_cast<float>(px[idxB]) * inv255;
            }

            if (!cms_->run(ctx_, 0, srcBuf_, dstBuf_, n))
                return false;

            for (size_t i = 0; i < n; ++i)
            {
                uint8_t* px = p + i * static_cast<size_t>(channels);
                float vr = dstBuf_[i * 3 + 0];
                float vg = dstBuf_[i * 3 + 1];
                float vb = dstBuf_[i * 3 + 2];
                if (!(vr >= 0.0f)) vr = 0.0f; else if (vr > 1.0f) vr = 1.0f;
                if (!(vg >= 0.0f)) vg = 0.0f; else if (vg > 1.0f) vg = 1.0f;
                if (!(vb >= 0.0f)) vb = 0.0f; else if (vb > 1.0f) vb = 1.0f;
                px[idxR] = static_cast<uint8_t>(vr * 255.0f + 0.5f);
                px[1]    = static_cast<uint8_t>(vg * 255.0f + 0.5f);
                px[idxB] = static_cast<uint8_t>(vb * 255.0f + 0.5f);
            }
            offset += n;
        }
        return true;
    }

    bool convertInPlaceU16(uint16_t* pixels, int width, int height, int channels, bool isBgr = false) const
    {
        if (!ctx_ || !pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4))
            return false;

        const size_t totalPixels = static_cast<size_t>(width) * static_cast<size_t>(height);
        const float inv65535 = 1.0f / 65535.0f;
        const int idxR = isBgr ? 2 : 0;
        const int idxB = isBgr ? 0 : 2;
        size_t offset = 0;

        while (offset < totalPixels)
        {
            const size_t n = std::min<size_t>(chunkCap_, totalPixels - offset);
            uint16_t* p = pixels + offset * static_cast<size_t>(channels);
            for (size_t i = 0; i < n; ++i)
            {
                const uint16_t* px = p + i * static_cast<size_t>(channels);
                srcBuf_[i * 3 + 0] = static_cast<float>(px[idxR]) * inv65535;
                srcBuf_[i * 3 + 1] = static_cast<float>(px[1]) * inv65535;
                srcBuf_[i * 3 + 2] = static_cast<float>(px[idxB]) * inv65535;
            }

            if (!cms_->run(ctx_, 0, srcBuf_, dstBuf_, n))
                return false;

            for (size_t i = 0; i < n; ++i)
            {
                uint16_t* px = p + i * static_cast<size_t>(channels);
                float vr = dstBuf_[i * 3 + 0];
                float vg = dstBuf_[i * 3 + 1];
                float vb = dstBuf_[i * 3 + 2];
                if (!(vr >= 0.0f)) vr = 0.0f; else if (vr > 1.0f) vr = 1.0f;
                if (!(vg >= 0.0f)) vg = 0.0f; else if (vg > 1.0f) vg = 1.0f;
                if (!(vb >= 0.0f)) vb = 0.0f; else if (vb > 1.0f) vb = 1.0f;
                px[idxR] = static_cast<uint16_t>(vr * 65535.0f + 0.5f);
                px[1]    = static_cast<uint16_t>(vg * 65535.0f + 0.5f);
                px[idxB] = static_cast<uint16_t>(vb * 65535.0f + 0.5f);
            }
            offset += n;
        }
        return true;
    }

private:
    std::vector<uint8_t> iccStorage_;
    const JxlCmsInterface* cms_ = nullptr;
    void* ctx_ = nullptr;
    float* srcBuf_ = nullptr;
    float* dstBuf_ = nullptr;
    size_t chunkCap_ = kChunkPixels;
};

#else

#include <skcms.h>

// Standalone skcms keeps wide-gamut previews available in Standard builds.
class SrIccToSrgbConverter
{
public:
    SrIccToSrgbConverter() = default;
    SrIccToSrgbConverter(const SrIccToSrgbConverter&) = delete;
    SrIccToSrgbConverter& operator=(const SrIccToSrgbConverter&) = delete;

    void reset()
    {
        active_ = false;
        profile_ = {};
        iccStorage_.clear();
    }

    bool isActive() const { return active_; }

    bool init(const uint8_t* data, size_t size, size_t = 0)
    {
        reset();
        if (!sr_is_valid_rgb_icc(data, size))
            return false;
        // Parsed tags point into the input buffer for the lifetime of the decoder.
        iccStorage_.assign(data, data + size);
        active_ = skcms_Parse(iccStorage_.data(), size, &profile_) &&
                  !skcms_ApproximatelyEqualProfiles(&profile_, skcms_sRGB_profile());
        return active_;
    }

    bool convertInPlace(uint8_t* pixels, int width, int height, int channels, bool bgr = false) const
    {
        const auto format = channels == 4
            ? (bgr ? skcms_PixelFormat_BGRA_8888 : skcms_PixelFormat_RGBA_8888)
            : (bgr ? skcms_PixelFormat_BGR_888 : skcms_PixelFormat_RGB_888);
        return transform(pixels, width, height, channels, format);
    }

    bool convertInPlaceU16(uint16_t* pixels, int width, int height, int channels, bool bgr = false) const
    {
        const auto format = channels == 4
            ? (bgr ? skcms_PixelFormat_BGRA_16161616LE : skcms_PixelFormat_RGBA_16161616LE)
            : (bgr ? skcms_PixelFormat_BGR_161616LE : skcms_PixelFormat_RGB_161616LE);
        return transform(pixels, width, height, channels, format);
    }

private:
    bool transform(void* pixels, int width, int height, int channels, skcms_PixelFormat format) const
    {
        if (!active_ || !pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4))
            return false;
        return skcms_Transform(pixels, format, skcms_AlphaFormat_Unpremul, &profile_,
                               pixels, format, skcms_AlphaFormat_Unpremul, skcms_sRGB_profile(),
                               static_cast<size_t>(width) * height);
    }

    bool active_ = false;
    skcms_ICCProfile profile_ = {};
    std::vector<uint8_t> iccStorage_;
};

#endif // SR_ENABLE_CODEC_JXL

// In-place convert 8-bit RGB/RGBA (or BGR/BGRA) pixels from an embedded wide-gamut RGB ICC profile
// into sRGB.
static inline bool sr_convert_icc_to_srgb_u8(uint8_t* pixels, int width, int height, int channels,
                                             const uint8_t* iccData, size_t iccSize, bool isBgr = false)
{
    if (!pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4))
        return false;
    const size_t totalPixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    SrIccToSrgbConverter conv;
    if (!conv.init(iccData, iccSize, totalPixels))
        return false;
    return conv.convertInPlace(pixels, width, height, channels, isBgr);
}

// In-place convert 16-bit RGB/RGBA (or BGR/BGRA) pixels from an embedded wide-gamut RGB ICC profile
// into sRGB.
static inline bool sr_convert_icc_to_srgb_u16(uint16_t* pixels, int width, int height, int channels,
                                              const uint8_t* iccData, size_t iccSize, bool isBgr = false)
{
    if (!pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4))
        return false;
    const size_t totalPixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    SrIccToSrgbConverter conv;
    if (!conv.init(iccData, iccSize, totalPixels))
        return false;
    return conv.convertInPlaceU16(pixels, width, height, channels, isBgr);
}

#endif // SR_CMS_H
