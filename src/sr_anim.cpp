#include "sr_anim.h"
#include "sr_codec.h"
#include "sr_internal.h"
#include "sr_probe.h"
#include "common_image.h"
#include "avif_image.h"
#include "sr_cms.h"

#define JXL_STATIC_DEFINE
#include <jxl/decode.h>
#include <jxl/cms.h>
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

struct AnimBackendMeta
{
    std::string format;
    int rawWidth = 0;
    int rawHeight = 0;
    int orientation = 1;
    bool isAnimated = false;
    int frameCount = 0;
    int loopCount = 1;
    bool handlesTransform = false;
    std::vector<uint8_t> iccProfile;
};

class IAnimBackend
{
public:
    virtual ~IAnimBackend() = default;
    virtual bool open(const uint8_t* data, size_t size, bool autoTransform,
                      AnimBackendMeta& meta, std::string& err, std::string& errCode) = 0;
    // Returns: 1 = frame decoded, 0 = EOF, -1 = error
    virtual int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                             int& outDurationMs, std::string& err, std::string& errCode) = 0;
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
    return out == "auto" || out == "rgb" || out == "rgba" || out == "bgra" || out == "auto_bgra";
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
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        const WebPData webp_data = { data, size };
        WebPDemuxer* demux = WebPDemux(&webp_data);
        if (!demux)
        {
            err = "failed to parse webp animation";
            errCode = "io_error";
            return false;
        }

        uint32_t flags = WebPDemuxGetI(demux, WEBP_FF_FORMAT_FLAGS);
        hasAlpha_ = (flags & ALPHA_FLAG) != 0;
        int orientation = 1;
        if (flags & EXIF_FLAG)
        {
            WebPChunkIterator chunk_iter;
            if (WebPDemuxGetChunk(demux, "EXIF", 1, &chunk_iter))
            {
                orientation = get_exif_orientation(chunk_iter.chunk.bytes, chunk_iter.chunk.size);
                WebPDemuxReleaseChunkIterator(&chunk_iter);
            }
        }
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
        WebPDemuxDelete(demux);

        WebPAnimDecoderOptions opt;
        if (!WebPAnimDecoderOptionsInit(&opt))
        {
            err = "failed to init webp anim decoder options";
            errCode = "io_error";
            return false;
        }
        opt.color_mode = MODE_RGBA;
        opt.use_threads = 0;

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

        prevTimestamp_ = 0;
        eof_ = false;
        meta.format = "webp";
        meta.rawWidth = static_cast<int>(info_.canvas_width);
        meta.rawHeight = static_cast<int>(info_.canvas_height);
        meta.orientation = orientation;
        meta.isAnimated = (info_.frame_count > 1);
        meta.frameCount = sr_clamp_u32_to_int(info_.frame_count);
        meta.loopCount = (info_.frame_count <= 1) ? 1 : sr_clamp_u32_to_int(info_.loop_count);
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
        if (!dec_ || eof_ || !WebPAnimDecoderHasMoreFrames(dec_))
            return 0;

        uint8_t* frame_rgba = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(dec_, &frame_rgba, &timestamp) || !frame_rgba)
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
        outC = hasAlpha_ ? 4 : 3;
        outDurationMs = duration;

        const size_t pixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
        outBuf.resize(pixels * static_cast<size_t>(outC));
        if (outC == 4)
        {
            std::memcpy(outBuf.data(), frame_rgba, pixels * 4u);
        }
        else
        {
            const uint8_t* src = frame_rgba;
            uint8_t* dst = outBuf.data();
            for (size_t p = 0; p < pixels; ++p, src += 4, dst += 3)
            {
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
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
    bool hasAlpha_ = true;
    int prevTimestamp_ = 0;
    bool eof_ = false;
};

// ---------------------------------------------------------------------------
// 2. AVIF Animated Backend
// ---------------------------------------------------------------------------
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
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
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
        meta.isAnimated = (totalFrames_ > 1);
        meta.frameCount = totalFrames_;
        meta.loopCount = sr_avif_normalize_loop_count(totalFrames_, dec_->repetitionCount);
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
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
        if (!sr_check_decode_dims(img->width, img->height, err, errCode))
            return -1;

        const int ch = hasAlpha_ ? 4 : 3;
        avifRGBImage rgb;
        avifRGBImageSetDefaults(&rgb, img);
        rgb.format = hasAlpha_ ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_RGB;
        rgb.depth = 8u;
        rgb.alphaPremultiplied = AVIF_FALSE;
        rgb.maxThreads = 1;

        const size_t fullRowBytes = static_cast<size_t>(img->width) * static_cast<size_t>(ch);
        const size_t fullBytes = fullRowBytes * static_cast<size_t>(img->height);
        fullBuf_.resize(fullBytes);
        rgb.pixels = fullBuf_.data();
        rgb.rowBytes = static_cast<uint32_t>(fullRowBytes);

        res = avifImageYUVToRGB(img, &rgb);
        if (res != AVIF_RESULT_OK)
        {
            err = avifResultToString(res);
            errCode = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
            return -1;
        }

        avifCropRect cropRect;
        sr_avif_compute_crop_rect(img, cropRect);
        outW = static_cast<int>(cropRect.width);
        outH = static_cast<int>(cropRect.height);
        outC = ch;

        const size_t cropRowBytes = static_cast<size_t>(outW) * static_cast<size_t>(ch);
        outBuf.resize(cropRowBytes * static_cast<size_t>(outH));
        if (cropRect.x == 0 && cropRect.y == 0 && cropRect.width == img->width && cropRect.height == img->height)
        {
            std::memcpy(outBuf.data(), fullBuf_.data(), fullBytes);
        }
        else
        {
            const uint8_t* srcBase = fullBuf_.data() +
                static_cast<size_t>(cropRect.y) * fullRowBytes +
                static_cast<size_t>(cropRect.x) * static_cast<size_t>(ch);
            for (int y = 0; y < outH; ++y)
            {
                std::memcpy(outBuf.data() + static_cast<size_t>(y) * cropRowBytes,
                            srcBase + static_cast<size_t>(y) * fullRowBytes,
                            cropRowBytes);
            }
        }

        if (totalFrames_ > 1)
        {
            int dur = static_cast<int>(std::lround(dec_->imageTiming.duration * 1000.0));
            outDurationMs = (dur < 0) ? 0 : dur;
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
    bool hasAlpha_ = false;
    int totalFrames_ = 1;
    bool eof_ = false;
    std::vector<uint8_t> fullBuf_;
};

// ---------------------------------------------------------------------------
// 3. JXL Animated Backend
// ---------------------------------------------------------------------------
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
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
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

        // Keep orientation so outer pipeline handles autoTransform uniformly without double-rotation.
        if (JxlDecoderSetKeepOrientation(dec_, JXL_TRUE) != JXL_DEC_SUCCESS ||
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
        bool gotInfo = false;
        bool isAnim = false;

        for (;;)
        {
            JxlDecoderStatus st = JxlDecoderProcessInput(dec_);
            if (st == JXL_DEC_BASIC_INFO)
            {
                if (JxlDecoderGetBasicInfo(dec_, &info_) != JXL_DEC_SUCCESS)
                {
                    err = "failed to read jxl basic info";
                    errCode = "io_error";
                    return false;
                }
                if (!sr_check_decode_dims(info_.xsize, info_.ysize, err, errCode))
                    return false;
                gotInfo = true;
                if (info_.have_animation != JXL_TRUE)
                {
                    isAnim = false;
                    break;
                }
                isAnim = true;
            }
            else if (st == JXL_DEC_COLOR_ENCODING)
            {
                continue;
            }
            else if (st == JXL_DEC_FRAME)
            {
                JxlFrameHeader fh;
                if (JxlDecoderGetFrameHeader(dec_, &fh) == JXL_DEC_SUCCESS && fh.is_last == JXL_TRUE)
                    isAnim = false;
                break;
            }
            else
            {
                if (!gotInfo)
                {
                    err = "failed to parse jxl header";
                    errCode = "io_error";
                    return false;
                }
                break;
            }
        }

        if (!gotInfo)
        {
            err = "incomplete jxl header";
            errCode = "io_error";
            return false;
        }

        channels_ = (info_.alpha_bits > 0) ? 4 : 3;
        isAnim_ = isAnim;

        // Rewind (preserving all subscribed events, KeepOrientation, UnpremultiplyAlpha, Coalescing!)
        if (!rewindInput(err, errCode))
            return false;

        meta.format = "jxl";
        meta.rawWidth = static_cast<int>(info_.xsize);
        meta.rawHeight = static_cast<int>(info_.ysize);
        meta.orientation = (info_.orientation >= 1 && info_.orientation <= 8) ? static_cast<int>(info_.orientation) : 1;
        meta.isAnimated = isAnim_;
        meta.frameCount = isAnim_ ? 0 : 1;
        meta.loopCount = isAnim_ ? sr_clamp_u32_to_int(info_.animation.num_loops) : 1;
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
        if (!dec_ || eof_)
            return 0;

        JxlPixelFormat fmt = {
            static_cast<uint32_t>(channels_),
            JXL_TYPE_UINT8,
            JXL_NATIVE_ENDIAN,
            0
        };
        int durationMs = 0;

        for (;;)
        {
            JxlDecoderStatus st = JxlDecoderProcessInput(dec_);
            if (st == JXL_DEC_BASIC_INFO)
            {
                continue;
            }
            else if (st == JXL_DEC_COLOR_ENCODING)
            {
                if (info_.num_color_channels == 3)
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
                if (isAnim_)
                {
                    JxlFrameHeader fh;
                    if (JxlDecoderGetFrameHeader(dec_, &fh) == JXL_DEC_SUCCESS && info_.animation.tps_numerator > 0)
                    {
                        double ms = static_cast<double>(fh.duration) * 1000.0 *
                                    static_cast<double>(info_.animation.tps_denominator) /
                                    static_cast<double>(info_.animation.tps_numerator);
                        durationMs = static_cast<int>(std::lround(ms));
                        if (durationMs < 0)
                            durationMs = 0;
                    }
                }
            }
            else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
            {
                size_t bufSize = 0;
                if (JxlDecoderImageOutBufferSize(dec_, &fmt, &bufSize) != JXL_DEC_SUCCESS || bufSize == 0)
                {
                    err = "jxl output buffer size query failed";
                    errCode = "io_error";
                    return -1;
                }
                const size_t expected = static_cast<size_t>(info_.xsize) * static_cast<size_t>(info_.ysize) * static_cast<size_t>(channels_);
                if (bufSize > expected)
                {
                    err = "jxl output buffer size mismatch";
                    errCode = "io_error";
                    return -1;
                }
                outBuf.resize(expected);
                if (JxlDecoderSetImageOutBuffer(dec_, &fmt, outBuf.data(), bufSize) != JXL_DEC_SUCCESS)
                {
                    err = "jxl set output buffer failed";
                    errCode = "io_error";
                    return -1;
                }
            }
            else if (st == JXL_DEC_FULL_IMAGE)
            {
                outW = static_cast<int>(info_.xsize);
                outH = static_cast<int>(info_.ysize);
                outC = channels_;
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
                err = "jxl animation frame decode error";
                errCode = "io_error";
                return -1;
            }
        }
    }

    bool reset(std::string& err, std::string& errCode) override
    {
        return rewindInput(err, errCode);
    }

private:
    bool rewindInput(std::string& err, std::string& errCode)
    {
        if (!dec_)
        {
            err = "jxl decoder closed";
            errCode = "io_error";
            return false;
        }
        JxlDecoderRewind(dec_);
        if (JxlDecoderSetInput(dec_, data_, size_) != JXL_DEC_SUCCESS)
        {
            err = "jxl rewind input failed";
            errCode = "io_error";
            return false;
        }
        JxlDecoderCloseInput(dec_);
        eof_ = false;
        return true;
    }

    JxlDecoder* dec_ = nullptr;
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    JxlBasicInfo info_{};
    int channels_ = 4;
    bool isAnim_ = false;
    bool eof_ = false;
};

// ---------------------------------------------------------------------------
// 4. GIF Streaming Backend (stb_image stbi__gif_load_next + two_back)
// ---------------------------------------------------------------------------
class GifAnimBackend : public IAnimBackend
{
public:
    ~GifAnimBackend() override
    {
        freeGifState();
    }

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
        data_ = data;
        size_ = size;

        int w = 0, h = 0, frames = 0, loopCount = 1;
        bool hasAlpha = false;
        if (!sr_gif_scan_info(data, size, w, h, frames, loopCount, hasAlpha))
        {
            err = "failed to parse gif header";
            errCode = "io_error";
            return false;
        }
        if (!sr_check_decode_dims(static_cast<uint64_t>(w), static_cast<uint64_t>(h), err, errCode))
            return false;

        screenW_ = w;
        screenH_ = h;
        resetGifState();

        meta.format = "gif";
        meta.rawWidth = w;
        meta.rawHeight = h;
        meta.orientation = 1;
        meta.isAnimated = (frames > 1);
        meta.frameCount = frames;
        meta.loopCount = loopCount;
        meta.handlesTransform = false;
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
        if (eof_)
            return 0;

        // CRITICAL: Clear ONLY g_.delay before next frame; NEVER clear g_.eflags (used for prior frame disposal).
        g_.delay = 0;
        int comp = 0;
        stbi_uc* u = stbi__gif_load_next(&ctx_, &g_, &comp, 4, hasTwoBack_ ? twoBack_.data() : nullptr);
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
        outBuf.resize(frameBytes);
        std::memcpy(outBuf.data(), u, frameBytes);

        // Maintain two_back snapshot for DISPOSE_PREVIOUS (dispose == 3).
        // If current frame uses DISPOSE_BACKGROUND (dispose == 2), snapshot the post-disposal canvas
        // (restoring background pixels where g_.history[pi] != 0) so a following dispose==3 restores cleanly.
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
                    {
                        std::memcpy(twoBack_.data() + pi * 4u, g_.background + pi * 4u, 4u);
                    }
                }
            }
            hasTwoBack_ = true;
        }

        outW = g_.w;
        outH = g_.h;
        outC = 4;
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
    stbi__context ctx_{};
    stbi__gif g_{};
    std::vector<uint8_t> twoBack_;
    bool hasTwoBack_ = false;
    bool eof_ = false;
};

// ---------------------------------------------------------------------------
// 5. APNG Streaming Backend (Pure-C SR_NOINLINE setjmp isolation)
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

static void apng_stream_blend_over(unsigned char** rows_dst, unsigned char** rows_src,
                                   unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
    for (unsigned int j = 0; j < h; ++j)
    {
        const unsigned char* sp = rows_src[j];
        unsigned char* dp = rows_dst[j + y] + static_cast<size_t>(x) * 4u;
        for (unsigned int i = 0; i < w; ++i, sp += 4, dp += 4)
        {
            if (sp[3] == 255)
            {
                std::memcpy(dp, sp, 4);
            }
            else if (sp[3] != 0)
            {
                if (dp[3] != 0)
                {
                    int u = sp[3] * 255;
                    int v = (255 - sp[3]) * dp[3];
                    int al = u + v;
                    dp[0] = static_cast<unsigned char>((sp[0] * u + dp[0] * v) / al);
                    dp[1] = static_cast<unsigned char>((sp[1] * u + dp[1] * v) / al);
                    dp[2] = static_cast<unsigned char>((sp[2] * u + dp[2] * v) / al);
                    dp[3] = static_cast<unsigned char>(al / 255);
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
    unsigned int total_frames;    // libpng num_frames (includes hidden IDAT if first_hidden==1)
    unsigned int first_hidden;    // 0 or 1
    unsigned int cur_index;       // next libpng frame index to read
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

SR_NOINLINE static void apng_stream_destroy_core(ApngStreamCore* st)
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

    // Skip hidden default IDAT frame immediately if present
    if (first == 1u)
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

    // Apply disposal to canvas for subsequent frame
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
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        (void)autoTransform;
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
        meta.orientation = sr_png_find_exif_orientation(data_, size_);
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

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
        if (!core_.png_ptr || core_.cur_index >= core_.total_frames)
            return 0;

        outW = static_cast<int>(core_.width);
        outH = static_cast<int>(core_.height);
        outC = 4;
        outBuf.resize(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4u);

        int dur = 0;
        int rc = apng_stream_next_core(&core_, outBuf.data(), &dur);
        if (rc < 0)
        {
            // Destroy corrupted png_struct immediately after longjmp so subsequent calls safely see EOF.
            apng_stream_destroy_core(&core_);
            err = "apng frame decode error";
            errCode = "io_error";
            return -1;
        }
        if (rc == 0)
            return 0;

        outDurationMs = dur;
        return 1;
    }

    bool reset(std::string& err, std::string& errCode) override
    {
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
    explicit StaticSingleFrameBackend(const SrProbeResult& preProbed)
        : preProbed_(preProbed) {}

    bool open(const uint8_t* data, size_t size, bool autoTransform,
              AnimBackendMeta& meta, std::string& err, std::string& errCode) override
    {
        data_ = data;
        size_ = size;
        autoTransform_ = autoTransform;

        if (!preProbed_.isSuc)
        {
            err = preProbed_.err;
            errCode = preProbed_.errorCode;
            return false;
        }

        if (!sr_check_decode_dims(static_cast<uint64_t>(preProbed_.width), static_cast<uint64_t>(preProbed_.height), err, errCode))
            return false;

        emitted_ = false;
        meta.format = preProbed_.format;
        meta.rawWidth = preProbed_.width;
        meta.rawHeight = preProbed_.height;
        meta.orientation = preProbed_.orientation;
        meta.isAnimated = false;
        meta.frameCount = 1;
        meta.loopCount = 1;
        meta.handlesTransform = true; // sr_decode_raw applies autoTransform & ICC->sRGB directly
        return true;
    }

    int nextRawFrame(std::vector<uint8_t>& outBuf, int& outW, int& outH, int& outC,
                     int& outDurationMs, std::string& err, std::string& errCode) override
    {
        if (emitted_)
            return 0;

        SrDecodeRawResult rawRes;
        sr_decode_raw(data_, static_cast<unsigned int>(size_), 0, autoTransform_ ? 1 : 0, rawRes, 0, 0, "auto");
        if (!rawRes.isSuc || !rawRes.data || rawRes.dataSize == 0)
        {
            if (rawRes.data) free(rawRes.data);
            err = rawRes.err.empty() ? "decode static frame error" : rawRes.err;
            errCode = (!rawRes.errorCode.empty() && rawRes.errorCode != "ok") ? rawRes.errorCode : "io_error";
            return -1;
        }

        outBuf.assign(static_cast<const uint8_t*>(rawRes.data),
                      static_cast<const uint8_t*>(rawRes.data) + rawRes.dataSize);
        free(rawRes.data);

        outW = rawRes.width;
        outH = rawRes.height;
        outC = rawRes.channels;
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
    SrProbeResult preProbed_;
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
    nextFrameIndex_ = 0;
    error_ = msg;
    errorCode_ = code;
    iccProfile_.clear();
    backend_.reset();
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

void SrAnimDecoder::init(const uint8_t* data, size_t size,
                         int maxEdge, int maxWidth, int maxHeight,
                         int autoTransformOverride, const char* pixelFormat)
{
    std::lock_guard<std::mutex> lock(mtx_);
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

    // Probe header first to select the optimal streaming backend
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
        else if (pr.format == "avif")
            backend_.reset(new AvifAnimBackend());
        else if (pr.format == "jxl")
            backend_.reset(new JxlAnimBackend());
        else if (pr.format == "gif")
            backend_.reset(new GifAnimBackend());
        else if (pr.format == "apng")
            backend_.reset(new ApngAnimBackend());
        else
            backend_.reset(new StaticSingleFrameBackend(pr));
    }
    else
    {
        backend_.reset(new StaticSingleFrameBackend(pr));
    }

    AnimBackendMeta meta;
    std::string err, errCode;
    if (!backend_->open(rawData_.data(), rawData_.size(), autoTransform_, meta, err, errCode))
    {
        setInvalidLocked(err.empty() ? "failed to open animation decoder" : err,
                         (!errCode.empty() && errCode != "ok") ? errCode : "io_error");
        return;
    }

    format_ = meta.format;
    orientation_ = meta.orientation;
    backendHandlesTransform_ = meta.handlesTransform;
    isAnimated_ = meta.isAnimated;
    frameCount_ = meta.frameCount;
    loopCount_ = meta.loopCount;
    iccProfile_.swap(meta.iccProfile);

    const bool swapWH = (!backendHandlesTransform_) && autoTransform_ && (orientation_ >= 5 && orientation_ <= 8);
    origWidth_ = swapWH ? meta.rawHeight : meta.rawWidth;
    origHeight_ = swapWH ? meta.rawWidth : meta.rawHeight;

    computeTargetDimsLocked();
    valid_ = true;
    error_.clear();
    errorCode_ = "ok";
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
        backend_.reset();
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
    backend_.reset();
    iccProfile_.clear();
    std::vector<uint8_t>().swap(rawData_);
}

SrAnimFrame SrAnimDecoder::nextFrame()
{
    std::lock_guard<std::mutex> lock(mtx_);
    SrAnimFrame frame;
    if (!valid_ || closed_ || !backend_)
    {
        frame.status = SrAnimFrame::EOF_REACHED;
        return frame;
    }

    std::vector<uint8_t> rawBuf;
    int curW = 0, curH = 0, curC = 0, durationMs = 0;
    std::string err, errCode;
    int rc = backend_->nextRawFrame(rawBuf, curW, curH, curC, durationMs, err, errCode);
    if (rc == 0)
    {
        frame.status = SrAnimFrame::EOF_REACHED;
        return frame;
    }
    if (rc < 0 || rawBuf.empty() || curW <= 0 || curH <= 0 || (curC != 3 && curC != 4))
    {
        frame.status = SrAnimFrame::ERR;
        frame.frameIndex = nextFrameIndex_;
        frame.err = err.empty() ? "animation frame decode failed" : err;
        frame.errorCode = (!errCode.empty() && errCode != "ok") ? errCode : "io_error";
        return frame;
    }

    // Step 1: Apply autoTransform orientation (if backend did not already apply it)
    if (!backendHandlesTransform_ && autoTransform_ && orientation_ >= 2 && orientation_ <= 8)
    {
        int rotW = curW;
        int rotH = curH;
        uint8_t* rotated = apply_orientation(rawBuf.data(), rotW, rotH, curC, orientation_);
        if (!rotated)
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "out of memory rotating animation frame";
            frame.errorCode = "oom";
            return frame;
        }
        const size_t rotBytes = static_cast<size_t>(rotW) * static_cast<size_t>(rotH) * static_cast<size_t>(curC);
        rawBuf.assign(rotated, rotated + rotBytes);
        free(rotated);
        curW = rotW;
        curH = rotH;
    }

    // Step 2: Resize from raw/oriented canvas to targetWidth_ x targetHeight_
    std::vector<uint8_t> resizedBuf;
    uint8_t* stagePtr = rawBuf.data();
    int stageW = curW;
    int stageH = curH;

    if (targetWidth_ > 0 && targetHeight_ > 0 && (targetWidth_ != curW || targetHeight_ != curH))
    {
        resizedBuf.resize(static_cast<size_t>(targetWidth_) * static_cast<size_t>(targetHeight_) * static_cast<size_t>(curC));
        if (!sr_resize_u8_pixels(rawBuf.data(), curW, curH, resizedBuf.data(), targetWidth_, targetHeight_, curC))
        {
            frame.status = SrAnimFrame::ERR;
            frame.frameIndex = nextFrameIndex_;
            frame.err = "failed to resize animation frame";
            frame.errorCode = "io_error";
            return frame;
        }
        stagePtr = resizedBuf.data();
        stageW = targetWidth_;
        stageH = targetHeight_;
    }

    // Step 2.5: Convert embedded wide-gamut RGB ICC (e.g. Display P3) to sRGB for consistent playback
    if (!iccProfile_.empty())
    {
        sr_convert_icc_to_srgb_u8(stagePtr, stageW, stageH, curC, iccProfile_.data(), iccProfile_.size());
    }

    // Step 3: Convert pixel format (auto / rgb / rgba / bgra / auto_bgra)
    int outC = curC;
    std::string finalFmt;
    if (!sr_convert_pixel_format_u8(stagePtr, stageW, stageH, curC, reqPixelFormat_, frame.pixels, outC, finalFmt))
    {
        frame.status = SrAnimFrame::ERR;
        frame.frameIndex = nextFrameIndex_;
        frame.err = "failed to convert pixel format";
        frame.errorCode = "oom";
        return frame;
    }

    frame.status = SrAnimFrame::OK;
    frame.width = stageW;
    frame.height = stageH;
    frame.channels = outC;
    frame.pixelFormat = finalFmt;
    frame.durationMs = (durationMs < 0) ? 0 : durationMs;
    frame.frameIndex = nextFrameIndex_++;
    frame.err.clear();
    frame.errorCode = "ok";
    return frame;
}
