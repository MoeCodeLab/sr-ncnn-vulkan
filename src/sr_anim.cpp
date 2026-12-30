#include "sr_anim.h"
#include "sr_codec.h"
#include "sr_internal.h"
#include "sr_probe.h"
#include "common_image.h"
#ifdef SR_ENABLE_CODEC_AVIF
#include "avif_image.h"
#endif
#include "sr_cms.h"

#ifdef SR_ENABLE_CODEC_JXL
#ifndef JXL_STATIC_DEFINE
#define JXL_STATIC_DEFINE
#endif
#ifndef JXL_CMS_STATIC_DEFINE
#define JXL_CMS_STATIC_DEFINE
#endif
#ifndef JXL_THREADS_STATIC_DEFINE
#define JXL_THREADS_STATIC_DEFINE
#endif
#include <jxl/decode.h>
#include <jxl/cms.h>
#include <jxl/thread_parallel_runner.h>
#endif
#include "webp/demux.h"
#include <png.h>
#include <setjmp.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <climits>

#ifndef SR_NOINLINE
#if defined(_MSC_VER)
#define SR_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define SR_NOINLINE __attribute__((noinline))
#else
#define SR_NOINLINE
#endif
#endif

static inline int sr_pixfmt_channels(SrPixFmt fmt)
{
    return (fmt == SrPixFmt::RGB) ? 3 : 4;
}

static inline const char* sr_pixfmt_name(SrPixFmt fmt)
{
    switch (fmt)
    {
    case SrPixFmt::RGB:  return "rgb";
    case SrPixFmt::RGBA: return "rgba";
    case SrPixFmt::BGRA: return "bgra";
    }
    return "rgba";
}

static inline SrPixFmt sr_resolve_target_fmt(const std::string& reqPixelFmt, bool hasAlpha)
{
    if (reqPixelFmt == "rgb")
        return SrPixFmt::RGB;
    if (reqPixelFmt == "rgba")
        return SrPixFmt::RGBA;
    if (reqPixelFmt == "bgra")
        return SrPixFmt::BGRA;
    if (reqPixelFmt == "auto_bgra" || reqPixelFmt == "auto_qt")
        return hasAlpha ? SrPixFmt::BGRA : SrPixFmt::RGB;
    // "auto"
    return hasAlpha ? SrPixFmt::RGBA : SrPixFmt::RGB;
}

static inline bool sr_can_inplace_convert(SrPixFmt srcFmt, SrPixFmt dstFmt)
{
    if (srcFmt == dstFmt)
        return true;
    return (srcFmt == SrPixFmt::RGBA && dstFmt == SrPixFmt::BGRA) ||
           (srcFmt == SrPixFmt::BGRA && dstFmt == SrPixFmt::RGBA);
}

struct AnimBackendMeta
{
    std::string format;
    int rawWidth = 0;
    int rawHeight = 0;
    int orientation = 1;
    bool hasAlpha = true;
    bool isAnimated = false;
    int frameCount = 0;
    int loopCount = 1;
    bool handlesTransform = false;
    bool handlesResize = false;
    std::vector<uint8_t> iccProfile;
};

struct AnimDecodeContext
{
    int maxEdge = 0;
    int maxWidth = 0;
    int maxHeight = 0;
    int targetWidth = 0;
    int targetHeight = 0;
    std::string reqPixelFormat;
    uint8_t* directDst = nullptr;
    size_t directDstSize = 0;
    SrPixFmt directDstFmt = SrPixFmt::RGBA;
};

class IAnimBackend
{
public:
    virtual ~IAnimBackend() = default;
    virtual bool open(const uint8_t* data, size_t size, bool autoTransform,
                      const SrProbeResult& probe, const std::string& reqPixelFormat,
                      AnimBackendMeta& meta, std::string& err, std::string& errCode) = 0;
    // Returns: 1 = frame decoded, 0 = EOF, -1 = error
    virtual int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                             int& outW, int& outH, SrPixFmt& outFmt,
                             int& outDurationMs, bool& usedDirectDst,
                             std::string& err, std::string& errCode) = 0;
    virtual bool reset(std::string& err, std::string& errCode) = 0;
};

namespace {

static bool anim_normalize_pixel_format(const char* pixelFormat, std::string& out)
{
    out = pixelFormat ? pixelFormat : "bgra";
    for (size_t i = 0; i < out.size(); ++i)
    {
        unsigned char ch = static_cast<unsigned char>(out[i]);
        if (ch >= 'A' && ch <= 'Z')
            out[i] = static_cast<char>(ch + ('a' - 'A'));
    }
    return out == "auto" || out == "rgb" || out == "rgba" || out == "bgra" || out == "auto_bgra" || out == "auto_qt";
}

// ---------------------------------------------------------------------------
// 1. WebP Animated Backend
// ---------------------------------------------------------------------------
class WebpAnimBackend : public IAnimBackend
{
public:
    ~WebpAnimBackend() override
    {
        if (dec_)
        {
            WebPAnimDecoderDelete(dec_);
            dec_ = nullptr;
        }
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        if (!sr_check_decode_dims(static_cast<uint64_t>(probe.origWidth), static_cast<uint64_t>(probe.origHeight), err, errCode))
            return false;

        hasAlpha_ = probe.hasAlpha;
        const SrPixFmt targetFmt = sr_resolve_target_fmt(reqPixelFormat, hasAlpha_);

        WebPAnimDecoderOptions opt;
        if (!WebPAnimDecoderOptionsInit(&opt))
        {
            err = "failed to init webp anim decoder options";
            errCode = "io_error";
            return false;
        }

        // MODE_BGRA / MODE_RGBA are both non-premultiplied in libwebp.
        if (targetFmt == SrPixFmt::BGRA)
        {
            opt.color_mode = MODE_BGRA;
            outFmt_ = SrPixFmt::BGRA;
        }
        else if (targetFmt == SrPixFmt::RGBA)
        {
            opt.color_mode = MODE_RGBA;
            outFmt_ = SrPixFmt::RGBA;
        }
        else
        {
            opt.color_mode = MODE_RGBA;
            outFmt_ = hasAlpha_ ? SrPixFmt::RGBA : SrPixFmt::RGB;
        }

        const int threads = sr_calc_decode_threads(static_cast<uint64_t>(probe.origWidth),
                                                   static_cast<uint64_t>(probe.origHeight),
                                                   SrDecodeCodec::WEBP);
        opt.use_threads = (threads > 1) ? 1 : 0;

        const WebPData webp_data = { data, size };
        dec_ = WebPAnimDecoderNew(&webp_data, &opt);
        if (!dec_)
        {
            err = "failed to create webp anim decoder";
            errCode = "io_error";
            return false;
        }

        if (!WebPAnimDecoderGetInfo(dec_, &info_))
        {
            err = "failed to get webp anim info";
            errCode = "io_error";
            return false;
        }

        if (!sr_check_decode_dims(info_.canvas_width, info_.canvas_height, err, errCode))
            return false;

        // Reuse decoder's internal demuxer instead of creating a duplicate WebPDemuxer.
        const WebPDemuxer* demux = WebPAnimDecoderGetDemuxer(dec_);
        if (demux)
        {
            uint32_t flags = WebPDemuxGetI(demux, WEBP_FF_FORMAT_FLAGS);
            if (flags & ICCP_FLAG)
            {
                WebPChunkIterator chunk_iter;
                if (WebPDemuxGetChunk(demux, "ICCP", 1, &chunk_iter))
                {
                    if (sr_is_valid_rgb_icc(chunk_iter.chunk.bytes, chunk_iter.chunk.size))
                    {
                        meta.iccProfile.assign(chunk_iter.chunk.bytes, chunk_iter.chunk.bytes + chunk_iter.chunk.size);
                    }
                    WebPDemuxReleaseChunkIterator(&chunk_iter);
                }
            }
        }

        prevTimestamp_ = 0;
        eof_ = false;
        meta.format = "webp";
        meta.rawWidth = static_cast<int>(info_.canvas_width);
        meta.rawHeight = static_cast<int>(info_.canvas_height);
        meta.orientation = probe.orientation;
        meta.hasAlpha = hasAlpha_;
        meta.isAnimated = (info_.frame_count > 1);
        meta.frameCount = sr_clamp_u32_to_int(info_.frame_count);
        meta.loopCount = (info_.frame_count <= 1) ? 1 : sr_clamp_u32_to_int(info_.loop_count);
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (!dec_ || eof_ || !WebPAnimDecoderHasMoreFrames(dec_))
            return 0;

        uint8_t* frame_px = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(dec_, &frame_px, &timestamp) || !frame_px)
        {
            eof_ = true;
            err = "failed to decode webp animation frame";
            errCode = "io_error";
            return -1;
        }

        int duration = timestamp - prevTimestamp_;
        if (duration < 0)
            duration = 0;
        prevTimestamp_ = timestamp;

        outW = static_cast<int>(info_.canvas_width);
        outH = static_cast<int>(info_.canvas_height);
        outFmt = outFmt_;
        outDurationMs = duration;

        const size_t pixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
        const int outC = sr_pixfmt_channels(outFmt_);
        const size_t outBytes = pixels * static_cast<size_t>(outC);

        uint8_t* dst = nullptr;
        if (ctx.directDst && ctx.directDstSize == outBytes && sr_can_inplace_convert(outFmt_, ctx.directDstFmt))
        {
            dst = ctx.directDst;
            usedDirectDst = true;
        }
        else
        {
            outBuf.resize(outBytes);
            dst = outBuf.data();
        }

        // Never mutate frame_px (libwebp internal canvas); always copy out.
        if (outC == 4)
        {
            std::memcpy(dst, frame_px, outBytes);
            if (!hasAlpha_)
            {
                // Ensure uncovered canvas regions on opaque WebPs have A=255 consistently across RGBA/BGRA.
                uint8_t* ap = dst + 3;
                for (size_t p = 0; p < pixels; ++p, ap += 4)
                    *ap = 255;
            }
        }
        else
        {
            const uint8_t* src = frame_px;
            uint8_t* d = dst;
            for (size_t p = 0; p < pixels; ++p, src += 4, d += 3)
            {
                d[0] = src[0];
                d[1] = src[1];
                d[2] = src[2];
            }
        }
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        if (!dec_)
        {
            err = "webp decoder closed";
            errCode = "io_error";
            return false;
        }
        WebPAnimDecoderReset(dec_);
        prevTimestamp_ = 0;
        eof_ = false;
        return true;
    }

private:
    WebPAnimDecoder* dec_ = nullptr;
    WebPAnimInfo info_{};
    SrPixFmt outFmt_ = SrPixFmt::BGRA;
    bool hasAlpha_ = true;
    int prevTimestamp_ = 0;
    bool eof_ = false;
};

// ---------------------------------------------------------------------------
// 2. AVIF Animated Backend
// ---------------------------------------------------------------------------
#ifdef SR_ENABLE_CODEC_AVIF
class AvifAnimBackend : public IAnimBackend
{
public:
    ~AvifAnimBackend() override
    {
        if (dec_)
        {
            avifDecoderDestroy(dec_);
            dec_ = nullptr;
        }
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        (void)probe;
        (void)reqPixelFormat;
        dec_ = avifDecoderCreate();
        if (!dec_)
        {
            err = "failed to create avif decoder";
            errCode = "oom";
            return false;
        }
        sr_avif_configure_decoder(dec_, false);

        avifResult res = avifDecoderSetIOMemory(dec_, data, size);
        if (res == AVIF_RESULT_OK)
            res = avifDecoderParse(dec_);
        if (res != AVIF_RESULT_OK || !dec_->image || dec_->image->width == 0 || dec_->image->height == 0)
        {
            err = (res != AVIF_RESULT_OK) ? avifResultToString(res) : "failed to parse avif";
            errCode = sr_avif_is_oom_result(res, dec_) ? "oom" : "io_error";
            return false;
        }

        if (!sr_check_decode_dims(dec_->image->width, dec_->image->height, err, errCode))
            return false;

        // Set adaptive thread count after parse, before first avifDecoderNextImage() initializes libaom.
        decodeThreads_ = sr_calc_decode_threads(dec_->image->width, dec_->image->height, SrDecodeCodec::AVIF);
        dec_->maxThreads = decodeThreads_;

        hasAlpha_ = (dec_->alphaPresent != AVIF_FALSE);
        totalFrames_ = (dec_->imageCount > 0) ? dec_->imageCount : 1;
        eof_ = false;

        if (dec_->image->icc.data && sr_is_valid_rgb_icc(dec_->image->icc.data, dec_->image->icc.size))
        {
            meta.iccProfile.assign(dec_->image->icc.data, dec_->image->icc.data + dec_->image->icc.size);
        }

        avifCropRect cropRect;
        sr_avif_compute_crop_rect(dec_->image, cropRect);

        meta.format = "avif";
        meta.rawWidth = static_cast<int>(cropRect.width);
        meta.rawHeight = static_cast<int>(cropRect.height);
        meta.orientation = sr_avif_compute_orientation(dec_->image);
        meta.hasAlpha = hasAlpha_;
        meta.isAnimated = (totalFrames_ > 1);
        meta.frameCount = totalFrames_;
        meta.loopCount = sr_avif_normalize_loop_count(totalFrames_, dec_->repetitionCount);
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (!dec_ || eof_)
            return 0;

        avifResult res = avifDecoderNextImage(dec_);
        if (res == AVIF_RESULT_NO_IMAGES_REMAINING)
        {
            eof_ = true;
            return 0;
        }
        if (res != AVIF_RESULT_OK)
        {
            eof_ = true;
            err = avifResultToString(res);
            errCode = sr_avif_is_oom_result(res, dec_) ? "oom" : "io_error";
            return -1;
        }

        const avifImage* img = dec_->image;
        if (!img || !sr_check_decode_dims(img->width, img->height, err, errCode))
        {
            eof_ = true;
            if (!img)
            {
                err = "missing avif image";
                errCode = "io_error";
            }
            return -1;
        }

        avifCropRect cropRect;
        sr_avif_compute_crop_rect(img, cropRect);
        outW = static_cast<int>(cropRect.width);
        outH = static_cast<int>(cropRect.height);
        const bool noCrop = (cropRect.x == 0 && cropRect.y == 0 &&
                             cropRect.width == img->width && cropRect.height == img->height);

        const SrPixFmt targetFmt = sr_resolve_target_fmt(ctx.reqPixelFormat, hasAlpha_);
        const bool willDownscale = (ctx.targetWidth > 0 && ctx.targetHeight > 0 &&
            (static_cast<uint64_t>(ctx.targetWidth) * static_cast<uint64_t>(ctx.targetHeight) <
             static_cast<uint64_t>(cropRect.width) * static_cast<uint64_t>(cropRect.height)));

        avifRGBFormat avifFmt = AVIF_RGB_FORMAT_RGBA;
        if (!hasAlpha_ && willDownscale)
        {
            // Keep 3 channels when downscaling opaque AVIF so stbir_resize avoids 4th-channel alpha weighting.
            avifFmt = AVIF_RGB_FORMAT_RGB;
            outFmt = SrPixFmt::RGB;
        }
        else if (targetFmt == SrPixFmt::BGRA)
        {
            avifFmt = AVIF_RGB_FORMAT_BGRA;
            outFmt = SrPixFmt::BGRA;
        }
        else if (targetFmt == SrPixFmt::RGBA || hasAlpha_)
        {
            avifFmt = AVIF_RGB_FORMAT_RGBA;
            outFmt = SrPixFmt::RGBA;
        }
        else
        {
            avifFmt = AVIF_RGB_FORMAT_RGB;
            outFmt = SrPixFmt::RGB;
        }

        const int ch = sr_pixfmt_channels(outFmt);
        avifRGBImage rgb;
        avifRGBImageSetDefaults(&rgb, img);
        rgb.format = avifFmt;
        rgb.depth = 8u;
        rgb.alphaPremultiplied = AVIF_FALSE;
        const uint64_t imgPixels = static_cast<uint64_t>(img->width) * static_cast<uint64_t>(img->height);
        // Avoid libavif reformat.c per-frame OS thread spawn on <1080p YUV444/YUV422 frames.
        rgb.maxThreads = (imgPixels >= 2000000ULL) ? std::min(2, decodeThreads_) : 1;

        const size_t fullRowBytes = static_cast<size_t>(img->width) * static_cast<size_t>(ch);
        const size_t fullBytes = fullRowBytes * static_cast<size_t>(img->height);
        const size_t cropRowBytes = static_cast<size_t>(outW) * static_cast<size_t>(ch);
        const size_t cropBytes = cropRowBytes * static_cast<size_t>(outH);
        rgb.rowBytes = static_cast<uint32_t>(fullRowBytes);

        const bool directEligible = (ctx.directDst && ctx.directDstSize == cropBytes &&
                                     sr_can_inplace_convert(outFmt, ctx.directDstFmt));

        if (noCrop)
        {
            // Zero-copy directly into PyBytes (directDst) or reusable rawBuf_!
            if (directEligible)
            {
                rgb.pixels = ctx.directDst;
                usedDirectDst = true;
            }
            else
            {
                outBuf.resize(fullBytes);
                rgb.pixels = outBuf.data();
            }

            res = avifImageYUVToRGB(img, &rgb);
            if (res != AVIF_RESULT_OK)
            {
                usedDirectDst = false;
                eof_ = true;
                err = avifResultToString(res);
                errCode = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
                return -1;
            }
        }
        else
        {
            fullBuf_.resize(fullBytes);
            rgb.pixels = fullBuf_.data();
            res = avifImageYUVToRGB(img, &rgb);
            if (res != AVIF_RESULT_OK)
            {
                eof_ = true;
                err = avifResultToString(res);
                errCode = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
                return -1;
            }

            uint8_t* dst = nullptr;
            if (directEligible)
            {
                dst = ctx.directDst;
                usedDirectDst = true;
            }
            else
            {
                outBuf.resize(cropBytes);
                dst = outBuf.data();
            }

            const uint8_t* srcBase = fullBuf_.data() +
                static_cast<size_t>(cropRect.y) * fullRowBytes +
                static_cast<size_t>(cropRect.x) * static_cast<size_t>(ch);
            for (int y = 0; y < outH; ++y)
            {
                std::memcpy(dst + static_cast<size_t>(y) * cropRowBytes,
                            srcBase + static_cast<size_t>(y) * fullRowBytes,
                            cropRowBytes);
            }
        }

        if (totalFrames_ > 1)
        {
            outDurationMs = sr_safe_duration_ms(dec_->imageTiming.duration * 1000.0);
        }
        else
        {
            outDurationMs = 0;
        }
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        if (!dec_)
        {
            err = "avif decoder closed";
            errCode = "io_error";
            return false;
        }
        avifResult res = avifDecoderReset(dec_);
        if (res != AVIF_RESULT_OK)
        {
            err = avifResultToString(res);
            errCode = "io_error";
            return false;
        }
        eof_ = false;
        return true;
    }

private:
    avifDecoder* dec_ = nullptr;
    int decodeThreads_ = 1;
    bool hasAlpha_ = false;
    int totalFrames_ = 1;
    bool eof_ = false;
    std::vector<uint8_t> fullBuf_;
};
#endif // SR_ENABLE_CODEC_AVIF

// ---------------------------------------------------------------------------
// 3. JXL Animated Backend
// ---------------------------------------------------------------------------
#ifdef SR_ENABLE_CODEC_JXL
class JxlAnimBackend : public IAnimBackend
{
public:
    ~JxlAnimBackend() override
    {
        if (dec_)
        {
            JxlDecoderDestroy(dec_);
            dec_ = nullptr;
        }
        if (runner_)
        {
            JxlThreadParallelRunnerDestroy(runner_);
            runner_ = nullptr;
        }
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)reqPixelFormat;
        if (!sr_check_decode_dims(static_cast<uint64_t>(probe.origWidth), static_cast<uint64_t>(probe.origHeight), err, errCode))
            return false;

        data_ = data;
        size_ = size;

        dec_ = JxlDecoderCreate(nullptr);
        if (!dec_)
        {
            err = "failed to create jxl decoder";
            errCode = "oom";
            return false;
        }

        const JxlCmsInterface* cms = JxlGetDefaultCms();
        if (cms)
            JxlDecoderSetCms(dec_, *cms);

        // Bind parallel runner in kInited stage (before first ProcessInput) for large JXL only.
        const int threads = sr_calc_decode_threads(static_cast<uint64_t>(probe.origWidth),
                                                   static_cast<uint64_t>(probe.origHeight),
                                                   SrDecodeCodec::JXL);
        if (threads > 1)
        {
            runner_ = JxlThreadParallelRunnerCreate(nullptr, static_cast<size_t>(threads));
            if (runner_)
            {
                if (JxlDecoderSetParallelRunner(dec_, JxlThreadParallelRunner, runner_) != JXL_DEC_SUCCESS)
                {
                    JxlThreadParallelRunnerDestroy(runner_);
                    runner_ = nullptr;
                }
            }
        }

        // Let libjxl perform orientation natively inside its multithreaded output pipeline.
        if (JxlDecoderSetKeepOrientation(dec_, autoTransform ? JXL_FALSE : JXL_TRUE) != JXL_DEC_SUCCESS ||
            JxlDecoderSetUnpremultiplyAlpha(dec_, JXL_TRUE) != JXL_DEC_SUCCESS ||
            JxlDecoderSetCoalescing(dec_, JXL_TRUE) != JXL_DEC_SUCCESS ||
            JxlDecoderSubscribeEvents(dec_, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING | JXL_DEC_FRAME | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS ||
            JxlDecoderSetInput(dec_, data_, size_) != JXL_DEC_SUCCESS)
        {
            err = "failed to initialize jxl anim decoder";
            errCode = "io_error";
            return false;
        }
        JxlDecoderCloseInput(dec_);

        std::memset(&info_, 0, sizeof(info_));
        hasInfo_ = false;
        channels_ = probe.hasAlpha ? 4 : 3;
        isAnim_ = probe.isAnimated;
        eof_ = false;

        meta.format = "jxl";
        meta.rawWidth = probe.width;
        meta.rawHeight = probe.height;
        meta.orientation = probe.orientation;
        meta.hasAlpha = probe.hasAlpha;
        meta.isAnimated = isAnim_;
        meta.frameCount = isAnim_ ? 0 : 1;
        meta.loopCount = probe.loopCount;
        meta.handlesTransform = true;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (!dec_ || eof_)
            return 0;

        int durationMs = 0;

        for (;;)
        {
            JxlDecoderStatus st = JxlDecoderProcessInput(dec_);
            if (st == JXL_DEC_BASIC_INFO)
            {
                if (JxlDecoderGetBasicInfo(dec_, &info_) != JXL_DEC_SUCCESS)
                {
                    eof_ = true;
                    err = "failed to read jxl basic info";
                    errCode = "io_error";
                    return -1;
                }
                if (!sr_check_decode_dims(info_.xsize, info_.ysize, err, errCode))
                {
                    eof_ = true;
                    return -1;
                }
                channels_ = (info_.alpha_bits > 0) ? 4 : 3;
                hasInfo_ = true;
            }
            else if (st == JXL_DEC_COLOR_ENCODING)
            {
                if (hasInfo_ && info_.num_color_channels == 3)
                {
                    JxlColorEncoding srgb;
                    std::memset(&srgb, 0, sizeof(srgb));
                    srgb.color_space = JXL_COLOR_SPACE_RGB;
                    srgb.white_point = JXL_WHITE_POINT_D65;
                    srgb.primaries = JXL_PRIMARIES_SRGB;
                    srgb.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
                    srgb.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
                    JxlDecoderSetOutputColorProfile(dec_, &srgb, nullptr, 0);
                }
            }
            else if (st == JXL_DEC_FRAME)
            {
                if (isAnim_ && hasInfo_)
                {
                    JxlFrameHeader fh;
                    if (JxlDecoderGetFrameHeader(dec_, &fh) == JXL_DEC_SUCCESS && info_.animation.tps_numerator > 0)
                    {
                        double ms = static_cast<double>(fh.duration) * 1000.0 *
                                    static_cast<double>(info_.animation.tps_denominator) /
                                    static_cast<double>(info_.animation.tps_numerator);
                        durationMs = sr_safe_duration_ms(ms);
                    }
                }
            }
            else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
            {
                if (!hasInfo_)
                {
                    eof_ = true;
                    err = "missing jxl basic info";
                    errCode = "io_error";
                    return -1;
                }
                JxlPixelFormat fmt = {
                    static_cast<uint32_t>(channels_),
                    JXL_TYPE_UINT8,
                    JXL_NATIVE_ENDIAN,
                    0
                };
                size_t bufSize = 0;
                if (JxlDecoderImageOutBufferSize(dec_, &fmt, &bufSize) != JXL_DEC_SUCCESS || bufSize == 0)
                {
                    eof_ = true;
                    err = "jxl output buffer size query failed";
                    errCode = "io_error";
                    return -1;
                }
                const size_t expected = static_cast<size_t>(info_.xsize) * static_cast<size_t>(info_.ysize) * static_cast<size_t>(channels_);
                if (bufSize > expected)
                {
                    eof_ = true;
                    err = "jxl output buffer size mismatch";
                    errCode = "io_error";
                    return -1;
                }

                const SrPixFmt curFmt = (channels_ == 4) ? SrPixFmt::RGBA : SrPixFmt::RGB;
                uint8_t* dst = nullptr;
                if (ctx.directDst && ctx.directDstSize == expected && sr_can_inplace_convert(curFmt, ctx.directDstFmt))
                {
                    dst = ctx.directDst;
                    usedDirectDst = true;
                }
                else
                {
                    outBuf.resize(expected);
                    dst = outBuf.data();
                    usedDirectDst = false;
                }

                if (JxlDecoderSetImageOutBuffer(dec_, &fmt, dst, bufSize) != JXL_DEC_SUCCESS)
                {
                    usedDirectDst = false;
                    eof_ = true;
                    err = "jxl set output buffer failed";
                    errCode = "io_error";
                    return -1;
                }
            }
            else if (st == JXL_DEC_FULL_IMAGE)
            {
                outW = static_cast<int>(info_.xsize);
                outH = static_cast<int>(info_.ysize);
                outFmt = (channels_ == 4) ? SrPixFmt::RGBA : SrPixFmt::RGB;
                outDurationMs = durationMs;
                return 1;
            }
            else if (st == JXL_DEC_SUCCESS)
            {
                eof_ = true;
                return 0;
            }
            else
            {
                eof_ = true;
                usedDirectDst = false;
                err = "jxl animation frame decode error";
                errCode = "io_error";
                return -1;
            }
        }
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        if (!dec_)
        {
            err = "jxl decoder closed";
            errCode = "io_error";
            return false;
        }
        // JxlDecoderRewind preserves runner_, keep_orientation, unpremul, coalescing, cms, and events.
        JxlDecoderRewind(dec_);
        if (JxlDecoderSetInput(dec_, data_, size_) != JXL_DEC_SUCCESS)
        {
            err = "failed to rewind jxl decoder";
            errCode = "io_error";
            return false;
        }
        JxlDecoderCloseInput(dec_);
        eof_ = false;
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    JxlDecoder* dec_ = nullptr;
    void* runner_ = nullptr;
    JxlBasicInfo info_{};
    bool hasInfo_ = false;
    int channels_ = 4;
    bool isAnim_ = false;
    bool eof_ = false;
};
#endif // SR_ENABLE_CODEC_JXL

// ---------------------------------------------------------------------------
// 4. GIF Streaming Backend (stb_image stbi__gif_load_next + on-demand two_back)
// ---------------------------------------------------------------------------
class GifAnimBackend : public IAnimBackend
{
public:
    ~GifAnimBackend() override
    {
        freeGifState();
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        (void)reqPixelFormat;
        if (!sr_check_decode_dims(static_cast<uint64_t>(probe.origWidth), static_cast<uint64_t>(probe.origHeight), err, errCode))
            return false;

        data_ = data;
        size_ = size;
        screenW_ = probe.origWidth;
        screenH_ = probe.origHeight;
        hasDisposePrev_ = probe.hasDisposePrev;
        resetGifState();

        meta.format = "gif";
        meta.rawWidth = probe.origWidth;
        meta.rawHeight = probe.origHeight;
        meta.orientation = 1;
        meta.hasAlpha = true; // GIF frames are decoded to 4-channel RGBA by stb_image
        meta.isAnimated = probe.isAnimated;
        meta.frameCount = probe.frameCount;
        meta.loopCount = probe.loopCount;
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (eof_)
            return 0;

        // Clear ONLY g_.delay before next frame; NEVER clear g_.eflags (used for prior frame disposal).
        g_.delay = 0;
        int comp = 0;
        stbi_uc* u = stbi__gif_load_next(&ctx_, &g_, &comp, 4, (hasDisposePrev_ && hasTwoBack_) ? twoBack_.data() : nullptr);
        if (u == reinterpret_cast<stbi_uc*>(&ctx_))
        {
            eof_ = true;
            return 0;
        }
        if (!u || g_.w <= 0 || g_.h <= 0)
        {
            eof_ = true;
            const char* reason = stbi_failure_reason();
            err = (reason && reason[0]) ? reason : "gif frame decode error";
            errCode = "io_error";
            return -1;
        }

        const size_t pixelCount = static_cast<size_t>(g_.w) * static_cast<size_t>(g_.h);
        const size_t frameBytes = pixelCount * 4u;
        uint8_t* dst = nullptr;
        if (ctx.directDst && ctx.directDstSize == frameBytes && sr_can_inplace_convert(SrPixFmt::RGBA, ctx.directDstFmt))
        {
            dst = ctx.directDst;
            usedDirectDst = true;
        }
        else
        {
            outBuf.resize(frameBytes);
            dst = outBuf.data();
        }
        std::memcpy(dst, u, frameBytes);

        // Maintain two_back snapshot ONLY when this GIF actually contains a DISPOSE_PREVIOUS (dispose == 3) frame.
        if (hasDisposePrev_)
        {
            int curDispose = (g_.eflags & 0x1C) >> 2;
            if (curDispose == 0 || curDispose == 1)
            {
                twoBack_.resize(frameBytes);
                std::memcpy(twoBack_.data(), u, frameBytes);
                hasTwoBack_ = true;
            }
            else if (curDispose == 2)
            {
                twoBack_.resize(frameBytes);
                std::memcpy(twoBack_.data(), u, frameBytes);
                if (g_.history && g_.background)
                {
                    for (size_t pi = 0; pi < pixelCount; ++pi)
                    {
                        if (g_.history[pi] != 0)
                            std::memcpy(twoBack_.data() + pi * 4u, g_.background + pi * 4u, 4u);
                    }
                }
                hasTwoBack_ = true;
            }
        }

        outW = g_.w;
        outH = g_.h;
        outFmt = SrPixFmt::RGBA;
        outDurationMs = (g_.delay > 0) ? g_.delay : 0;
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        (void)err;
        (void)errCode;
        resetGifState();
        return true;
    }

private:
    void freeGifState()
    {
        if (g_.out) { STBI_FREE(g_.out); g_.out = nullptr; }
        if (g_.history) { STBI_FREE(g_.history); g_.history = nullptr; }
        if (g_.background) { STBI_FREE(g_.background); g_.background = nullptr; }
    }

    void resetGifState()
    {
        freeGifState();
        std::memset(&g_, 0, sizeof(g_));
        stbi__start_mem(&ctx_, data_, static_cast<int>(size_));
        twoBack_.clear();
        hasTwoBack_ = false;
        eof_ = false;
    }

    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    int screenW_ = 0;
    int screenH_ = 0;
    bool hasDisposePrev_ = false;
    stbi__context ctx_{};
    stbi__gif g_{};
    std::vector<uint8_t> twoBack_;
    bool hasTwoBack_ = false;
    bool eof_ = false;
};

// ---------------------------------------------------------------------------
// 5. APNG Streaming Backend (Pure-C SR_NOINLINE setjmp isolation + canvas reuse)
// ---------------------------------------------------------------------------
struct ApngStreamReadCtx
{
    const unsigned char* data;
    size_t size;
    size_t offset;
};

static void apng_stream_err_fn(png_structp png_ptr, png_const_charp msg)
{
    (void)msg;
    png_longjmp(png_ptr, 1);
}

static void apng_stream_warn_fn(png_structp png_ptr, png_const_charp msg)
{
    (void)png_ptr;
    (void)msg;
}

static void apng_stream_read_fn(png_structp png_ptr, png_bytep dst, png_size_t len)
{
    ApngStreamReadCtx* rc = static_cast<ApngStreamReadCtx*>(png_get_io_ptr(png_ptr));
    if (!rc || len == 0)
        return;
    if (len > rc->size - rc->offset)
    {
        png_error(png_ptr, "apng stream unexpected EOF");
        return;
    }
    std::memcpy(dst, rc->data + rc->offset, len);
    rc->offset += len;
}

static inline unsigned char apng_div255_trunc(uint32_t x)
{
    // Bit-exact truncation identity for 0 <= x <= 65279: equals x / 255.
    return static_cast<unsigned char>((x + 1u + (x >> 8)) >> 8);
}

static void apng_stream_blend_over(unsigned char** rows_dst, unsigned char** rows_src,
                                   unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
    for (unsigned int j = 0; j < h; ++j)
    {
        const unsigned char* sp = rows_src[j];
        unsigned char* dp = rows_dst[j + y] + static_cast<size_t>(x) * 4u;
        for (unsigned int i = 0; i < w; ++i, sp += 4, dp += 4)
        {
            const unsigned char sa = sp[3];
            if (sa == 255)
            {
                std::memcpy(dp, sp, 4);
            }
            else if (sa != 0)
            {
                const unsigned char da = dp[3];
                if (da == 255)
                {
                    // Fast path: opaque destination pixel (zero integer divisions, bit-exact with / 255).
                    const uint32_t s = static_cast<uint32_t>(sa);
                    const uint32_t inv = 255u - s;
                    dp[0] = apng_div255_trunc(static_cast<uint32_t>(sp[0]) * s + static_cast<uint32_t>(dp[0]) * inv);
                    dp[1] = apng_div255_trunc(static_cast<uint32_t>(sp[1]) * s + static_cast<uint32_t>(dp[1]) * inv);
                    dp[2] = apng_div255_trunc(static_cast<uint32_t>(sp[2]) * s + static_cast<uint32_t>(dp[2]) * inv);
                }
                else if (da != 0)
                {
                    int u = static_cast<int>(sa) * 255;
                    int v = (255 - static_cast<int>(sa)) * static_cast<int>(da);
                    int al = u + v;
                    dp[0] = static_cast<unsigned char>((sp[0] * u + dp[0] * v) / al);
                    dp[1] = static_cast<unsigned char>((sp[1] * u + dp[1] * v) / al);
                    dp[2] = static_cast<unsigned char>((sp[2] * u + dp[2] * v) / al);
                    dp[3] = apng_div255_trunc(static_cast<uint32_t>(al));
                }
                else
                {
                    std::memcpy(dp, sp, 4);
                }
            }
        }
    }
}

struct ApngStreamCore
{
    png_structp png_ptr;
    png_infop info_ptr;
    ApngStreamReadCtx read_ctx;
    unsigned int width;
    unsigned int height;
    size_t row_bytes;
    size_t frame_bytes;
    unsigned int total_frames;
    unsigned int first_hidden;
    unsigned int cur_index;
    unsigned int num_plays;
    unsigned char* p_image;
    unsigned char* p_frame;
    unsigned char* p_temp;
    png_bytepp rows_image;
    png_bytepp rows_frame;
    unsigned char* icc_data;
    size_t icc_len;
    bool oom;
};

SR_NOINLINE static void apng_stream_destroy_png_only(ApngStreamCore* st)
{
    if (!st)
        return;
    if (st->png_ptr)
    {
        if (st->info_ptr)
            png_destroy_read_struct(&st->png_ptr, &st->info_ptr, nullptr);
        else
            png_destroy_read_struct(&st->png_ptr, nullptr, nullptr);
        st->png_ptr = nullptr;
        st->info_ptr = nullptr;
    }
}

SR_NOINLINE static void apng_stream_destroy_core(ApngStreamCore* st)
{
    if (!st)
        return;
    apng_stream_destroy_png_only(st);
    if (st->rows_frame) { free(st->rows_frame); st->rows_frame = nullptr; }
    if (st->rows_image) { free(st->rows_image); st->rows_image = nullptr; }
    if (st->p_temp) { free(st->p_temp); st->p_temp = nullptr; }
    if (st->p_frame) { free(st->p_frame); st->p_frame = nullptr; }
    if (st->p_image) { free(st->p_image); st->p_image = nullptr; }
    if (st->icc_data) { free(st->icc_data); st->icc_data = nullptr; st->icc_len = 0; }
}

// Pure-C noinline open: NO C++ RAII objects in scope when setjmp is active!
SR_NOINLINE static bool apng_stream_open_core(ApngStreamCore* st, const unsigned char* data, size_t size, uint64_t max_pixels)
{
    std::memset(st, 0, sizeof(*st));
    if (!data || size < 8 || png_sig_cmp(data, 0, 8) != 0)
        return false;

    st->read_ctx.data = data;
    st->read_ctx.size = size;
    st->read_ctx.offset = 8;

    st->png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, &apng_stream_err_fn, &apng_stream_warn_fn);
    if (!st->png_ptr)
        return false;
    st->info_ptr = png_create_info_struct(st->png_ptr);
    if (!st->info_ptr)
    {
        apng_stream_destroy_core(st);
        return false;
    }

    if (setjmp(png_jmpbuf(st->png_ptr)))
    {
        apng_stream_destroy_core(st);
        return false;
    }

    png_set_read_fn(st->png_ptr, &st->read_ctx, &apng_stream_read_fn);
    png_set_sig_bytes(st->png_ptr, 8);
    png_read_info(st->png_ptr, st->info_ptr);

    if (!png_get_valid(st->png_ptr, st->info_ptr, PNG_INFO_acTL))
    {
        apng_stream_destroy_core(st);
        return false;
    }

    unsigned int nFrames = 0;
    unsigned int nPlays = 0;
    png_get_acTL(st->png_ptr, st->info_ptr, &nFrames, &nPlays);
    unsigned int first = (png_get_first_frame_is_hidden(st->png_ptr, st->info_ptr) != 0) ? 1u : 0u;
    if (nFrames <= first + 1u)
    {
        apng_stream_destroy_core(st);
        return false;
    }

    png_uint_32 rawW = png_get_image_width(st->png_ptr, st->info_ptr);
    png_uint_32 rawH = png_get_image_height(st->png_ptr, st->info_ptr);
    if (rawW == 0 || rawH == 0)
    {
        apng_stream_destroy_core(st);
        return false;
    }
    if (static_cast<uint64_t>(rawW) > SR_MAX_DECODE_DIM ||
        static_cast<uint64_t>(rawH) > SR_MAX_DECODE_DIM ||
        (max_pixels > 0 && static_cast<uint64_t>(rawW) > max_pixels / static_cast<uint64_t>(rawH)))
    {
        st->oom = true;
        apng_stream_destroy_core(st);
        return false;
    }

    png_set_expand(st->png_ptr);
    if (png_get_bit_depth(st->png_ptr, st->info_ptr) == 16)
    {
#ifdef PNG_READ_SCALE_16_TO_8_SUPPORTED
        png_set_scale_16(st->png_ptr);
#else
        png_set_strip_16(st->png_ptr);
#endif
    }
    png_set_gray_to_rgb(st->png_ptr);
    png_set_add_alpha(st->png_ptr, 0xffu, PNG_FILLER_AFTER);
    png_set_interlace_handling(st->png_ptr);
    png_read_update_info(st->png_ptr, st->info_ptr);

    st->width = png_get_image_width(st->png_ptr, st->info_ptr);
    st->height = png_get_image_height(st->png_ptr, st->info_ptr);
    st->row_bytes = png_get_rowbytes(st->png_ptr, st->info_ptr);
    if (st->width == 0 || st->height == 0 || png_get_channels(st->png_ptr, st->info_ptr) != 4 ||
        st->row_bytes < static_cast<size_t>(st->width) * 4u ||
        static_cast<size_t>(st->height) > SIZE_MAX / st->row_bytes)
    {
        apng_stream_destroy_core(st);
        return false;
    }

    st->frame_bytes = static_cast<size_t>(st->height) * st->row_bytes;
    st->p_image = static_cast<unsigned char*>(calloc(1, st->frame_bytes));
    st->p_frame = static_cast<unsigned char*>(malloc(st->frame_bytes));
    st->p_temp = static_cast<unsigned char*>(malloc(st->frame_bytes));
    st->rows_image = static_cast<png_bytepp>(malloc(static_cast<size_t>(st->height) * sizeof(png_bytep)));
    st->rows_frame = static_cast<png_bytepp>(malloc(static_cast<size_t>(st->height) * sizeof(png_bytep)));
    if (!st->p_image || !st->p_frame || !st->p_temp || !st->rows_image || !st->rows_frame)
    {
        st->oom = true;
        apng_stream_destroy_core(st);
        return false;
    }

    for (unsigned int j = 0; j < st->height; ++j)
    {
        st->rows_image[j] = st->p_image + static_cast<size_t>(j) * st->row_bytes;
        st->rows_frame[j] = st->p_frame + static_cast<size_t>(j) * st->row_bytes;
    }

    st->total_frames = nFrames;
    st->first_hidden = first;
    st->num_plays = nPlays;
    st->cur_index = 0;

#ifdef PNG_iCCP_SUPPORTED
    {
        png_charp icc_name = nullptr;
        int icc_comp = 0;
        png_bytep icc_profile = nullptr;
        png_uint_32 icc_len = 0;
        if (png_get_iCCP(st->png_ptr, st->info_ptr, &icc_name, &icc_comp, &icc_profile, &icc_len) == PNG_INFO_iCCP &&
            sr_is_valid_rgb_icc(icc_profile, static_cast<size_t>(icc_len)))
        {
            unsigned char* icc_copy = static_cast<unsigned char*>(malloc(static_cast<size_t>(icc_len)));
            if (icc_copy)
            {
                std::memcpy(icc_copy, icc_profile, static_cast<size_t>(icc_len));
                st->icc_data = icc_copy;
                st->icc_len = static_cast<size_t>(icc_len);
            }
        }
    }
#endif

    if (first == 1u)
    {
        png_read_frame_head(st->png_ptr, st->info_ptr);
        png_read_image(st->png_ptr, st->rows_frame);
        st->cur_index = 1u;
    }

    return true;
}

// Pure-C noinline reset reusing p_image/p_frame/p_temp/rows_* canvas buffers (zero large malloc/free on loop).
SR_NOINLINE static bool apng_stream_reset_core(ApngStreamCore* st, const unsigned char* data, size_t size)
{
    if (!st || !data || size < 8 || !st->p_image || !st->p_frame || !st->p_temp ||
        !st->rows_image || !st->rows_frame || st->frame_bytes == 0)
    {
        return false;
    }

    // Destroy ONLY png_struct/info_ptr; NEVER memset(st, 0, sizeof(*st)) here!
    apng_stream_destroy_png_only(st);
    st->oom = false;
    st->read_ctx.data = data;
    st->read_ctx.size = size;
    st->read_ctx.offset = 8;
    st->cur_index = 0;
    std::memset(st->p_image, 0, st->frame_bytes);

    st->png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, &apng_stream_err_fn, &apng_stream_warn_fn);
    if (!st->png_ptr)
    {
        apng_stream_destroy_core(st);
        return false;
    }
    st->info_ptr = png_create_info_struct(st->png_ptr);
    if (!st->info_ptr)
    {
        apng_stream_destroy_core(st);
        return false;
    }

    if (setjmp(png_jmpbuf(st->png_ptr)))
    {
        apng_stream_destroy_core(st);
        return false;
    }

    png_set_read_fn(st->png_ptr, &st->read_ctx, &apng_stream_read_fn);
    png_set_sig_bytes(st->png_ptr, 8);
    png_read_info(st->png_ptr, st->info_ptr);

    png_set_expand(st->png_ptr);
    if (png_get_bit_depth(st->png_ptr, st->info_ptr) == 16)
    {
#ifdef PNG_READ_SCALE_16_TO_8_SUPPORTED
        png_set_scale_16(st->png_ptr);
#else
        png_set_strip_16(st->png_ptr);
#endif
    }
    png_set_gray_to_rgb(st->png_ptr);
    png_set_add_alpha(st->png_ptr, 0xffu, PNG_FILLER_AFTER);
    png_set_interlace_handling(st->png_ptr);
    png_read_update_info(st->png_ptr, st->info_ptr);

    if (png_get_image_width(st->png_ptr, st->info_ptr) != st->width ||
        png_get_image_height(st->png_ptr, st->info_ptr) != st->height ||
        png_get_rowbytes(st->png_ptr, st->info_ptr) != st->row_bytes)
    {
        apng_stream_destroy_core(st);
        return false;
    }

    if (st->first_hidden == 1u)
    {
        png_read_frame_head(st->png_ptr, st->info_ptr);
        png_read_image(st->png_ptr, st->rows_frame);
        st->cur_index = 1u;
    }

    return true;
}

// Pure-C noinline next frame: re-establishes setjmp on EVERY call with zero C++ RAII objects!
// Returns 1 = frame written to out_rgba, 0 = EOF, -1 = error.
SR_NOINLINE static int apng_stream_next_core(ApngStreamCore* st, unsigned char* out_rgba, int* out_duration_ms)
{
    if (!st || !st->png_ptr)
        return 0;
    if (st->cur_index >= st->total_frames)
        return 0;

    if (setjmp(png_jmpbuf(st->png_ptr)))
    {
        return -1;
    }

    unsigned int i = st->cur_index;
    png_uint_32 x0 = 0, y0 = 0, w0 = st->width, h0 = st->height;
    unsigned short delay_num = 1, delay_den = 10;
    unsigned char dop = PNG_DISPOSE_OP_NONE;
    unsigned char bop = PNG_BLEND_OP_SOURCE;

    png_read_frame_head(st->png_ptr, st->info_ptr);
    if (png_get_valid(st->png_ptr, st->info_ptr, PNG_INFO_fcTL))
    {
        png_get_next_frame_fcTL(st->png_ptr, st->info_ptr, &w0, &h0, &x0, &y0, &delay_num, &delay_den, &dop, &bop);
    }

    if (w0 == 0 || h0 == 0 || x0 > st->width || y0 > st->height ||
        w0 > st->width - x0 || h0 > st->height - y0)
    {
        return -1;
    }

    if (i == st->first_hidden)
    {
        bop = PNG_BLEND_OP_SOURCE;
        if (dop == PNG_DISPOSE_OP_PREVIOUS)
            dop = PNG_DISPOSE_OP_BACKGROUND;
    }

    png_read_image(st->png_ptr, st->rows_frame);

    if (dop == PNG_DISPOSE_OP_PREVIOUS)
        std::memcpy(st->p_temp, st->p_image, st->frame_bytes);

    if (bop == PNG_BLEND_OP_OVER)
    {
        apng_stream_blend_over(st->rows_image, st->rows_frame, x0, y0, w0, h0);
    }
    else
    {
        for (unsigned int j = 0; j < h0; ++j)
            std::memcpy(st->rows_image[j + y0] + static_cast<size_t>(x0) * 4u, st->rows_frame[j], static_cast<size_t>(w0) * 4u);
    }

    // Copy composited canvas to tightly packed RGBA output buffer
    const size_t dst_row = static_cast<size_t>(st->width) * 4u;
    if (st->row_bytes == dst_row)
    {
        std::memcpy(out_rgba, st->p_image, static_cast<size_t>(st->height) * dst_row);
    }
    else
    {
        for (unsigned int j = 0; j < st->height; ++j)
            std::memcpy(out_rgba + static_cast<size_t>(j) * dst_row, st->rows_image[j], dst_row);
    }

    if (dop == PNG_DISPOSE_OP_PREVIOUS)
    {
        std::memcpy(st->p_image, st->p_temp, st->frame_bytes);
    }
    else if (dop == PNG_DISPOSE_OP_BACKGROUND)
    {
        for (unsigned int j = 0; j < h0; ++j)
            std::memset(st->rows_image[j + y0] + static_cast<size_t>(x0) * 4u, 0, static_cast<size_t>(w0) * 4u);
    }

    int den = (delay_den == 0) ? 100 : static_cast<int>(delay_den);
    int dur_ms = static_cast<int>((static_cast<int64_t>(delay_num) * 1000) / den);
    *out_duration_ms = (dur_ms < 0) ? 0 : dur_ms;
    st->cur_index++;
    return 1;
}

class ApngAnimBackend : public IAnimBackend
{
public:
    ApngAnimBackend()
    {
        std::memset(&core_, 0, sizeof(core_));
    }

    ~ApngAnimBackend() override
    {
        apng_stream_destroy_core(&core_);
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        (void)reqPixelFormat;
        data_ = data;
        size_ = size;
        if (!apng_stream_open_core(&core_, data_, size_, sr_get_max_decode_pixels()))
        {
            if (core_.oom)
            {
                err = "image dimensions exceed maximum decode limit";
                errCode = "oom";
            }
            else
            {
                err = "failed to open apng stream";
                errCode = "io_error";
            }
            return false;
        }

        meta.format = "apng";
        meta.rawWidth = static_cast<int>(core_.width);
        meta.rawHeight = static_cast<int>(core_.height);
        meta.orientation = probe.orientation;
        meta.hasAlpha = true; // APNG stream outputs 4-channel RGBA
        meta.isAnimated = true;
        meta.frameCount = sr_clamp_u32_to_int(core_.total_frames - core_.first_hidden);
        meta.loopCount = sr_clamp_u32_to_int(core_.num_plays);
        meta.handlesTransform = false;
        if (core_.icc_data && core_.icc_len > 0)
        {
            meta.iccProfile.assign(core_.icc_data, core_.icc_data + core_.icc_len);
        }
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (!core_.png_ptr || core_.cur_index >= core_.total_frames)
            return 0;

        outW = static_cast<int>(core_.width);
        outH = static_cast<int>(core_.height);
        outFmt = SrPixFmt::RGBA;
        const size_t frameBytes = static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4u;

        uint8_t* dst = nullptr;
        if (ctx.directDst && ctx.directDstSize == frameBytes && sr_can_inplace_convert(SrPixFmt::RGBA, ctx.directDstFmt))
        {
            dst = ctx.directDst;
            usedDirectDst = true;
        }
        else
        {
            outBuf.resize(frameBytes);
            dst = outBuf.data();
        }

        int dur = 0;
        int rc = apng_stream_next_core(&core_, dst, &dur);
        if (rc < 0)
        {
            usedDirectDst = false;
            apng_stream_destroy_core(&core_);
            err = "apng frame decode error";
            errCode = "io_error";
            return -1;
        }
        if (rc == 0)
        {
            usedDirectDst = false;
            return 0;
        }

        outDurationMs = dur;
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        if (core_.p_image && apng_stream_reset_core(&core_, data_, size_))
            return true;

        apng_stream_destroy_core(&core_);
        if (!apng_stream_open_core(&core_, data_, size_, sr_get_max_decode_pixels()))
        {
            err = core_.oom ? "out of memory resetting apng" : "failed to reset apng stream";
            errCode = core_.oom ? "oom" : "io_error";
            return false;
        }
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    ApngStreamCore core_{};
};

// ---------------------------------------------------------------------------
// 6. Static Single-Frame Backend (JPG, PNG, BMP, static WebP/JXL/AVIF/GIF)
// ---------------------------------------------------------------------------
class StaticSingleFrameBackend : public IAnimBackend
{
public:
    StaticSingleFrameBackend() = default;

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              const SrProbeResult& probe, const std::string& reqPixelFormat,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)reqPixelFormat;
        data_ = data;
        size_ = size;
        autoTransform_ = autoTransform;

        if (!probe.isSuc)
        {
            err = probe.err;
            errCode = probe.errorCode;
            return false;
        }

        if (!sr_check_decode_dims(static_cast<uint64_t>(probe.width), static_cast<uint64_t>(probe.height), err, errCode))
            return false;

        emitted_ = false;
        meta.format = probe.format;
        meta.rawWidth = probe.width;
        meta.rawHeight = probe.height;
        meta.orientation = probe.orientation;
        meta.hasAlpha = probe.hasAlpha;
        meta.isAnimated = false;
        meta.frameCount = 1;
        meta.loopCount = 1;
        meta.handlesTransform = true; // sr_decode_raw handles autoTransform, ICC->sRGB, resize, and pixelFormat
        meta.handlesResize = true;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, const AnimDecodeContext& ctx,
                     int& outW, int& outH, SrPixFmt& outFmt,
                     int& outDurationMs, bool& usedDirectDst,
                     std::string& err, std::string& errCode) override
    {
        usedDirectDst = false;
        if (emitted_)
            return 0;

        // Pass live target bounds and pixelFormat so JPEG DCT scaling / WebP scaling run natively!
        SrDecodeRawResult rawRes;
        sr_decode_raw(data_, static_cast<unsigned int>(size_),
                      ctx.maxEdge, autoTransform_ ? 1 : 0, rawRes,
                      ctx.maxWidth, ctx.maxHeight, ctx.reqPixelFormat.c_str());
        if (!rawRes.isSuc || !rawRes.data || rawRes.dataSize == 0)
        {
            if (rawRes.data) free(rawRes.data);
            err = rawRes.err.empty() ? "decode static frame error" : rawRes.err;
            errCode = (!rawRes.errorCode.empty() && rawRes.errorCode != "ok") ? rawRes.errorCode : "io_error";
            return -1;
        }

        if (rawRes.pixelFormat == "bgra")
            outFmt = SrPixFmt::BGRA;
        else if (rawRes.pixelFormat == "rgba")
            outFmt = SrPixFmt::RGBA;
        else
            outFmt = SrPixFmt::RGB;

        if (ctx.directDst && ctx.directDstSize == rawRes.dataSize && ctx.directDstFmt == outFmt)
        {
            std::memcpy(ctx.directDst, rawRes.data, rawRes.dataSize);
            usedDirectDst = true;
        }
        else
        {
            outBuf.assign(static_cast<const uint8_t*>(rawRes.data),
                          static_cast<const uint8_t*>(rawRes.data) + rawRes.dataSize);
        }
        free(rawRes.data);

        outW = rawRes.width;
        outH = rawRes.height;
        outDurationMs = 0;
        emitted_ = true;
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        (void)err;
        (void)errCode;
        emitted_ = false;
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    bool autoTransform_ = true;
    bool emitted_ = false;
};

} // namespace

// ---------------------------------------------------------------------------
// SrAnimDecoder Implementation
// ---------------------------------------------------------------------------
SrAnimDecoder::SrAnimDecoder() = default;

SrAnimDecoder::~SrAnimDecoder()
{
    close();
}

void SrAnimDecoder::releaseWorkBuffersLocked()
{
    std::vector<uint8_t>().swap(rawBuf_);
    std::vector<uint8_t>().swap(orientBuf_);
    std::vector<uint8_t>().swap(resizedBuf_);
}

void SrAnimDecoder::setInvalidLocked(const std::string& msg, const std::string& code)
{
    valid_ = false;
    format_.clear();
    origWidth_ = 0;
    origHeight_ = 0;
    targetWidth_ = 0;
    targetHeight_ = 0;
    isAnimated_ = false;
    frameCount_ = 0;
    loopCount_ = 1;
    orientation_ = 1;
    backendHandlesTransform_ = false;
    sourceHasAlpha_ = true;
    nextFrameIndex_ = 0;
    error_ = msg;
    errorCode_ = code;
    expectedOutBytes_.store(0, std::memory_order_release);
    backend_.reset();
    cmsConverter_.reset();
    releaseWorkBuffersLocked();
    std::vector<uint8_t>().swap(rawData_);
}

void SrAnimDecoder::computeTargetDimsLocked()
{
    if (origWidth_ <= 0 || origHeight_ <= 0)
    {
        targetWidth_ = 0;
        targetHeight_ = 0;
        return;
    }
    double scale = 1.0;
    if (maxEdge_ > 0)
    {
        int maxDim = std::max(origWidth_, origHeight_);
        if (maxDim > maxEdge_)
            scale = std::min(scale, static_cast<double>(maxEdge_) / static_cast<double>(maxDim));
    }
    if (maxWidth_ > 0 && origWidth_ > maxWidth_)
        scale = std::min(scale, static_cast<double>(maxWidth_) / static_cast<double>(origWidth_));
    if (maxHeight_ > 0 && origHeight_ > maxHeight_)
        scale = std::min(scale, static_cast<double>(maxHeight_) / static_cast<double>(origHeight_));

    if (scale < 1.0)
    {
        targetWidth_ = std::max(1, static_cast<int>(std::lround(static_cast<double>(origWidth_) * scale)));
        targetHeight_ = std::max(1, static_cast<int>(std::lround(static_cast<double>(origHeight_) * scale)));
    }
    else
    {
        targetWidth_ = origWidth_;
        targetHeight_ = origHeight_;
    }
}

void SrAnimDecoder::updateExpectedOutBytesLocked()
{
    if (!valid_ || closed_ || targetWidth_ <= 0 || targetHeight_ <= 0)
    {
        expectedOutBytes_.store(0, std::memory_order_release);
        return;
    }
    const SrPixFmt targetFmt = sr_resolve_target_fmt(reqPixelFormat_, sourceHasAlpha_);
    const size_t dstC = static_cast<size_t>(sr_pixfmt_channels(targetFmt));
    const size_t w = static_cast<size_t>(targetWidth_);
    const size_t h = static_cast<size_t>(targetHeight_);
    if (h > SIZE_MAX / w || (w * h) > SIZE_MAX / dstC)
    {
        expectedOutBytes_.store(0, std::memory_order_release);
        return;
    }
    expectedOutBytes_.store(w * h * dstC, std::memory_order_release);
}

size_t SrAnimDecoder::expectedOutBytes() const
{
    return expectedOutBytes_.load(std::memory_order_acquire);
}

void SrAnimDecoder::init(const uint8_t* data, size_t size,
                         int maxEdge, int maxWidth, int maxHeight,
                         int autoTransformOverride, const char* pixelFormat)
{
    std::lock_guard<std::mutex> lock(mtx_);
    // CRITICAL: destroy old backend & CMS context BEFORE touching rawData_ (safe re-entrant __init__).
    backend_.reset();
    cmsConverter_.reset();
    expectedOutBytes_.store(0, std::memory_order_release);

    valid_ = false;
    closed_ = false;
    nextFrameIndex_ = 0;
    error_.clear();
    errorCode_ = "ok";

    if (!data || size == 0 || size > static_cast<size_t>(INT_MAX))
    {
        setInvalidLocked("invalid data", "invalid_arg");
        return;
    }
    if (maxEdge < 0 || maxWidth < 0 || maxHeight < 0)
    {
        setInvalidLocked("target dimensions must be non-negative", "invalid_arg");
        return;
    }
    if (!anim_normalize_pixel_format(pixelFormat, reqPixelFormat_))
    {
        setInvalidLocked("invalid pixelFormat", "invalid_arg");
        return;
    }

    maxEdge_ = maxEdge;
    maxWidth_ = maxWidth;
    maxHeight_ = maxHeight;
    autoTransform_ = (autoTransformOverride < 0) ? sr_get_global_auto_transform() : (autoTransformOverride != 0);

    // Deep-copy input compressed bytes so Python buffer lifetime is independent
    rawData_.assign(data, data + size);

    // Probe header once and share SrProbeResult with selected streaming backend
    SrProbeResult pr;
    sr_probe(rawData_.data(), static_cast<unsigned int>(rawData_.size()), autoTransform_ ? 1 : 0, pr);
    if (!pr.isSuc)
    {
        setInvalidLocked(pr.err.empty() ? "unsupported image format" : pr.err,
                         (!pr.errorCode.empty() && pr.errorCode != "ok") ? pr.errorCode : "unsupported");
        return;
    }

    if (pr.isAnimated)
    {
        if (pr.format == "webp")
            backend_.reset(new WebpAnimBackend());
#ifdef SR_ENABLE_CODEC_AVIF
        else if (pr.format == "avif")
            backend_.reset(new AvifAnimBackend());
#endif
#ifdef SR_ENABLE_CODEC_JXL
        else if (pr.format == "jxl")
            backend_.reset(new JxlAnimBackend());
#endif
        else if (pr.format == "gif")
            backend_.reset(new GifAnimBackend());
        else if (pr.format == "apng")
            backend_.reset(new ApngAnimBackend());
        else
            backend_.reset(new StaticSingleFrameBackend());
    }
    else
    {
        backend_.reset(new StaticSingleFrameBackend());
    }

    AnimBackendMeta meta;
    std::string err, errCode;
    if (!backend_->open(rawData_.data(), rawData_.size(), autoTransform_, pr, reqPixelFormat_, meta, err, errCode))
    {
        setInvalidLocked(err.empty() ? "failed to open animation decoder" : err,
                         (!errCode.empty() && errCode != "ok") ? errCode : "io_error");
        return;
    }

    format_ = meta.format;
    orientation_ = meta.orientation;
    backendHandlesTransform_ = meta.handlesTransform;
    sourceHasAlpha_ = meta.hasAlpha;
    isAnimated_ = meta.isAnimated;
    frameCount_ = meta.frameCount;
    loopCount_ = meta.loopCount;

    // Pre-filter standard sRGB and cache skcms context for wide-gamut ICC (e.g. Display P3).
    if (!meta.iccProfile.empty())
    {
        cmsConverter_.init(meta.iccProfile.data(), meta.iccProfile.size());
    }

    const bool swapWH = (!backendHandlesTransform_) && autoTransform_ && (orientation_ >= 5 && orientation_ <= 8);
    origWidth_ = swapWH ? meta.rawHeight : meta.rawWidth;
    origHeight_ = swapWH ? meta.rawWidth : meta.rawHeight;

    computeTargetDimsLocked();
    valid_ = true;
    error_.clear();
    errorCode_ = "ok";
    updateExpectedOutBytesLocked();
}

SrAnimSnapshot SrAnimDecoder::getSnapshot() const
{
    std::lock_guard<std::mutex> lock(mtx_);
    SrAnimSnapshot snap;
    snap.isValid = valid_ && !closed_;
    snap.format = format_;
    snap.width = targetWidth_;
    snap.height = targetHeight_;
    snap.origWidth = origWidth_;
    snap.origHeight = origHeight_;
    snap.isAnimated = isAnimated_;
    snap.frameCount = frameCount_;
    snap.loopCount = loopCount_;
    snap.error = error_;
    snap.errorCode = errorCode_;
    return snap;
}

bool SrAnimDecoder::setTargetSize(int maxWidth, int maxHeight, int maxEdge)
{
    std::lock_guard<std::mutex> lock(mtx_);
    if (!valid_ || closed_ || maxWidth < 0 || maxHeight < 0 || maxEdge < 0)
        return false;

    maxWidth_ = maxWidth;
    maxHeight_ = maxHeight;
    maxEdge_ = maxEdge;
    computeTargetDimsLocked();
    updateExpectedOutBytesLocked();
    return true;
}

bool SrAnimDecoder::reset()
{
    std::lock_guard<std::mutex> lock(mtx_);
    if (!valid_ || closed_ || !backend_)
        return false;

    std::string err, errCode;
    if (!backend_->reset(err, errCode))
    {
        valid_ = false;
        expectedOutBytes_.store(0, std::memory_order_release);
        backend_.reset();
        cmsConverter_.reset();
        releaseWorkBuffersLocked();
        error_ = err.empty() ? "failed to reset animation decoder" : err;
        errorCode_ = (!errCode.empty() && errCode != "ok") ? errCode : "io_error";
        return false;
    }
    nextFrameIndex_ = 0;
    return true;
}

void SrAnimDecoder::close()
{
    std::lock_guard<std::mutex> lock(mtx_);
    closed_ = true;
    valid_ = false;
    expectedOutBytes_.store(0, std::memory_order_release);
    backend_.reset();
    cmsConverter_.reset();
    releaseWorkBuffersLocked();
    std::vector<uint8_t>().swap(rawData_);
}

SrAnimFrame SrAnimDecoder::nextFrame()
{
    return nextFrameInto(nullptr, 0);
}

SrAnimFrame SrAnimDecoder::nextFrameInto(uint8_t* externalBuf, size_t externalBufSize)
{
    std::lock_guard<std::mutex> lock(mtx_);
    SrAnimFrame frame;
    if (!valid_ || closed_ || !backend_)
    {
        frame.status = SrAnimFrame::EOF_REACHED;
        return frame;
    }

    const bool willRotate = (!backendHandlesTransform_) && autoTransform_ && (orientation_ >= 2 && orientation_ <= 8);
    const bool willResize = (targetWidth_ > 0 && targetHeight_ > 0 &&
                             (targetWidth_ != origWidth_ || targetHeight_ != origHeight_));
    const SrPixFmt expectedFmt = sr_resolve_target_fmt(reqPixelFormat_, sourceHasAlpha_);
    const size_t expectedBytes = expectedOutBytes_.load(std::memory_order_relaxed);
    const bool canBackendDirect = (externalBuf != nullptr && externalBufSize > 0 &&
                                   externalBufSize == expectedBytes &&
                                   (!isAnimated_ || (!willRotate && !willResize)));

    AnimDecodeContext ctx;
    ctx.maxEdge = maxEdge_;
    ctx.maxWidth = maxWidth_;
    ctx.maxHeight = maxHeight_;
    ctx.targetWidth = targetWidth_;
    ctx.targetHeight = targetHeight_;
    ctx.reqPixelFormat = reqPixelFormat_;
    if (canBackendDirect)
    {
        ctx.directDst = externalBuf;
        ctx.directDstSize = externalBufSize;
        ctx.directDstFmt = expectedFmt;
    }

    int curW = 0, curH = 0, durationMs = 0;
    SrPixFmt curFmt = SrPixFmt::RGBA;
    bool usedDirectDst = false;
    std::string err, errCode;
    int rc = backend_->nextRawFrame(rawBuf_, ctx, curW, curH, curFmt, durationMs, usedDirectDst, err, errCode);
    if (rc == 0)
    {
        frame.status = SrAnimFrame::EOF_REACHED;
        return frame;
    }
    if (rc < 0 || curW <= 0 || curH <= 0 || (!usedDirectDst && rawBuf_.empty()))
    {
        frame.status = SrAnimFrame::ERR;
        frame.frameIndex = nextFrameIndex_;
        frame.err = err.empty() ? "animation frame decode failed" : err;
        frame.errorCode = (!errCode.empty() && errCode != "ok") ? errCode : "io_error";
        return frame;
    }

    uint8_t* stagePtr = usedDirectDst ? externalBuf : rawBuf_.data();
    int stageW = curW;
    int stageH = curH;
    SrPixFmt stageFmt = curFmt;
    int stageC = sr_pixfmt_channels(stageFmt);
    bool stageInExternal = usedDirectDst;

    const SrPixFmt finalFmt = sr_resolve_target_fmt(reqPixelFormat_, stageFmt != SrPixFmt::RGB);
    const int finalC = sr_pixfmt_channels(finalFmt);
    const bool sameChanCount = (stageC == finalC);

    const bool doRotate = (!backendHandlesTransform_) && autoTransform_ && (orientation_ >= 2 && orientation_ <= 8);
    const bool swapWH = doRotate && (orientation_ >= 5 && orientation_ <= 8);
    const int postOrientW = swapWH ? stageH : stageW;
    const int postOrientH = swapWH ? stageW : stageH;
    const bool doResize = (targetWidth_ > 0 && targetHeight_ > 0 &&
                           (targetWidth_ != postOrientW || targetHeight_ != postOrientH));

    const size_t finalW = static_cast<size_t>(doResize ? targetWidth_ : postOrientW);
    const size_t finalH = static_cast<size_t>(doResize ? targetHeight_ : postOrientH);
    const size_t finalBytes = finalW * finalH * static_cast<size_t>(finalC);
    const bool canFinalDirect = (externalBuf != nullptr && externalBufSize == finalBytes && sameChanCount);

    // Step 1 & 2: Resize and/or Orient.
    // Opt-6a: When downscaling AND rotating, resize FIRST to pre-rotation target dims, then rotate (1/scale^2 less work).
    if (doResize && doRotate)
    {
        const int preRotW = swapWH ? targetHeight_ : targetWidth_;
        const int preRotH = swapWH ? targetWidth_ : targetHeight_;
        const size_t preRotBytes = static_cast<size_t>(preRotW) * static_cast<size_t>(preRotH) * static_cast<size_t>(stageC);
        resizedBuf_.resize(preRotBytes);
        if (!sr_resize_u8_pixels(stagePtr, stageW, stageH, resizedBuf_.data(), preRotW, preRotH, stageC))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to resize animation frame";
            frame.errorCode = "io_error";
            return frame;
        }

        uint8_t* rotDst = nullptr;
        if (canFinalDirect)
        {
            rotDst = externalBuf;
            stageInExternal = true;
        }
        else
        {
            orientBuf_.resize(preRotBytes);
            rotDst = orientBuf_.data();
            stageInExternal = false;
        }
        int outW = 0, outH = 0;
        if (!apply_orientation_into(resizedBuf_.data(), rotDst, preRotW, preRotH, outW, outH, stageC, orientation_))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to rotate animation frame";
            frame.errorCode = "io_error";
            return frame;
        }
        stagePtr = rotDst;
        stageW = outW;
        stageH = outH;
    }
    else if (doResize)
    {
        const size_t dstBytes = static_cast<size_t>(targetWidth_) * static_cast<size_t>(targetHeight_) * static_cast<size_t>(stageC);
        uint8_t* resDst = nullptr;
        if (canFinalDirect && !stageInExternal)
        {
            resDst = externalBuf;
            stageInExternal = true;
        }
        else
        {
            resizedBuf_.resize(dstBytes);
            resDst = resizedBuf_.data();
            stageInExternal = false;
        }
        if (!sr_resize_u8_pixels(stagePtr, stageW, stageH, resDst, targetWidth_, targetHeight_, stageC))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to resize animation frame";
            frame.errorCode = "io_error";
            return frame;
        }
        stagePtr = resDst;
        stageW = targetWidth_;
        stageH = targetHeight_;
    }
    else if (doRotate)
    {
        const size_t rotBytes = static_cast<size_t>(stageW) * static_cast<size_t>(stageH) * static_cast<size_t>(stageC);
        uint8_t* rotDst = nullptr;
        if (canFinalDirect && !stageInExternal)
        {
            rotDst = externalBuf;
            stageInExternal = true;
        }
        else
        {
            orientBuf_.resize(rotBytes);
            rotDst = orientBuf_.data();
            stageInExternal = false;
        }
        int outW = 0, outH = 0;
        if (!apply_orientation_into(stagePtr, rotDst, stageW, stageH, outW, outH, stageC, orientation_))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to rotate animation frame";
            frame.errorCode = "io_error";
            return frame;
        }
        stagePtr = rotDst;
        stageW = outW;
        stageH = outH;
    }

    // Step 2.5: Persistent wide-gamut ICC -> sRGB conversion (supports both RGB/RGBA and BGRA order!)
    if (cmsConverter_.isActive())
    {
        cmsConverter_.convertInPlace(stagePtr, stageW, stageH, stageC, stageFmt == SrPixFmt::BGRA);
    }

    // Step 3: Final pixel format delivery (zero-copy / in-place swap into externalBuf when possible)
    const size_t outBytes = static_cast<size_t>(stageW) * static_cast<size_t>(stageH) * static_cast<size_t>(finalC);
    if (stageInExternal && externalBufSize == outBytes && sr_can_inplace_convert(stageFmt, finalFmt))
    {
        if (stageFmt != finalFmt)
        {
            sr_convert_pixel_format_into(externalBuf, stageFmt, externalBuf, finalFmt, stageW, stageH);
        }
        frame.usedExternalBuf = true;
    }
    else if (externalBuf != nullptr && externalBufSize == outBytes && !stageInExternal)
    {
        if (!sr_convert_pixel_format_into(stagePtr, stageFmt, externalBuf, finalFmt, stageW, stageH))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to convert pixel format";
            frame.errorCode = "io_error";
            return frame;
        }
        frame.usedExternalBuf = true;
    }
    else
    {
        frame.pixels.resize(outBytes);
        if (!sr_convert_pixel_format_into(stagePtr, stageFmt, frame.pixels.data(), finalFmt, stageW, stageH))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to convert pixel format";
            frame.errorCode = "io_error";
            return frame;
        }
        frame.usedExternalBuf = false;
    }

    frame.status = SrAnimFrame::OK;
    frame.width = stageW;
    frame.height = stageH;
    frame.channels = finalC;
    frame.pixelFormat = sr_pixfmt_name(finalFmt);
    frame.durationMs = (durationMs < 0) ? 0 : durationMs;
    frame.frameIndex = nextFrameIndex_++;
    frame.err.clear();
    frame.errorCode = "ok";
    return frame;
}
