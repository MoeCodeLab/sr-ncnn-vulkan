#include "sr_codec.h"
#include "sr_internal.h"
#include "sr_probe.h"
#include "other_image.h"
#include "sr_cms.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

bool sr_is_valid_save_format(const std::string& fmt)
{
    return fmt.empty() || !fmt.compare("jpg") || !fmt.compare("jpeg") ||
        !fmt.compare("png") || !fmt.compare("webp") ||
        !fmt.compare("bmp") || !fmt.compare("apng") ||
        !fmt.compare("gif") || !fmt.compare("ico") || !fmt.compare("tga")
#ifdef SR_ENABLE_CODEC_JXL
        || !fmt.compare("jxl")
#endif
#ifdef SR_ENABLE_CODEC_TIFF
        || !fmt.compare("tiff") || !fmt.compare("tif")
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
        || !fmt.compare("jp2") || !fmt.compare("j2k")
#endif
#if defined(SR_ENABLE_CODEC_AVIF) && defined(SR_ENABLE_AVIF_ENCODE)
        || !fmt.compare("avif")
#endif
        ;
}

bool sr_format_is_single_frame(const std::string& fmt)
{
    return !fmt.compare("jpg") || !fmt.compare("jpeg") ||
        !fmt.compare("png") || !fmt.compare("bmp") ||
        !fmt.compare("tiff") || !fmt.compare("tif") ||
        !fmt.compare("jp2") || !fmt.compare("j2k") ||
        !fmt.compare("ico") || !fmt.compare("tga");
}

bool sr_image_load(Task& v)
{
    return to_load(v);
}

bool sr_image_save(Task& v)
{
    return to_save(v);
}

bool sr_image_resize(Task& v)
{
    return check_to_resize(v);
}

bool sr_image_ensure_8bit(Task& v)
{
    return ensure_8bit_outimage(v);
}

const char* sr_image_last_error()
{
    return stbi_failure_reason();
}

bool sr_resize_u8_pixels(const uint8_t* src, int srcW, int srcH, uint8_t* dst, int dstW, int dstH, int channels)
{
    if (!src || !dst || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0 || (channels != 3 && channels != 4))
        return false;
    std::string resizeErr;
    std::string resizeCode;
    if (!sr_check_resize_work_mem(srcW, srcH, dstW, dstH, channels, resizeErr, resizeCode))
        return false;
    int alpha_channel = (channels == 4) ? 3 : STBIR_ALPHA_CHANNEL_NONE;
    int ok = stbir_resize(src, srcW, srcH, 0, dst, dstW, dstH, 0,
                          STBIR_TYPE_UINT8, channels, alpha_channel, 0,
                          STBIR_EDGE_CLAMP, STBIR_EDGE_CLAMP,
                          STBIR_FILTER_DEFAULT, STBIR_FILTER_DEFAULT,
                          STBIR_COLORSPACE_SRGB, nullptr);
    return ok != 0;
}

bool sr_convert_pixel_format_u8(const uint8_t* src, int w, int h, int srcC,
                                const std::string& reqPixelFmt,
                                std::vector<uint8_t>& outBuf, int& outC, std::string& finalPixelFmt)
{
    if (!src || w <= 0 || h <= 0 || (srcC != 3 && srcC != 4))
        return false;

    int dstC = srcC;
    if (reqPixelFmt == "auto")
    {
        dstC = srcC;
        finalPixelFmt = (srcC == 4) ? "rgba" : "rgb";
    }
    else if (reqPixelFmt == "auto_bgra" || reqPixelFmt == "auto_qt")
    {
        dstC = srcC;
        finalPixelFmt = (srcC == 4) ? "bgra" : "rgb";
    }
    else if (reqPixelFmt == "rgb")
    {
        dstC = 3;
        finalPixelFmt = "rgb";
    }
    else if (reqPixelFmt == "rgba")
    {
        dstC = 4;
        finalPixelFmt = "rgba";
    }
    else if (reqPixelFmt == "bgra")
    {
        dstC = 4;
        finalPixelFmt = "bgra";
    }
    else
    {
        return false;
    }

    const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (static_cast<size_t>(h) > SIZE_MAX / static_cast<size_t>(w) ||
        pixels > SIZE_MAX / static_cast<size_t>(dstC))
        return false;

    const size_t outBytes = pixels * static_cast<size_t>(dstC);
    outBuf.resize(outBytes);
    uint8_t* d = outBuf.data();

    if ((srcC == 3 && finalPixelFmt == "rgb") || (srcC == 4 && finalPixelFmt == "rgba"))
    {
        std::memcpy(d, src, outBytes);
    }
    else if (srcC == 4 && finalPixelFmt == "bgra")
    {
        for (size_t p = 0; p < pixels; ++p, src += 4, d += 4)
        {
            d[0] = src[2];
            d[1] = src[1];
            d[2] = src[0];
            d[3] = src[3];
        }
    }
    else if (srcC == 3 && finalPixelFmt == "rgba")
    {
        for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
        {
            d[0] = src[0];
            d[1] = src[1];
            d[2] = src[2];
            d[3] = 255;
        }
    }
    else if (srcC == 3 && finalPixelFmt == "bgra")
    {
        for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
        {
            d[0] = src[2];
            d[1] = src[1];
            d[2] = src[0];
            d[3] = 255;
        }
    }
    else // srcC == 4 && finalPixelFmt == "rgb"
    {
        for (size_t p = 0; p < pixels; ++p, src += 4, d += 3)
        {
            const uint32_t a = src[3];
            d[0] = static_cast<uint8_t>((static_cast<uint32_t>(src[0]) * a + 127u) / 255u);
            d[1] = static_cast<uint8_t>((static_cast<uint32_t>(src[1]) * a + 127u) / 255u);
            d[2] = static_cast<uint8_t>((static_cast<uint32_t>(src[2]) * a + 127u) / 255u);
        }
    }

    outC = dstC;
    return true;
}

bool sr_convert_pixel_format_into(const uint8_t* src, SrPixFmt srcFmt,
                                  uint8_t* dst, SrPixFmt dstFmt,
                                  int w, int h)
{
    if (!src || !dst || w <= 0 || h <= 0)
        return false;

    const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    const int srcC = (srcFmt == SrPixFmt::RGB) ? 3 : 4;
    const int dstC = (dstFmt == SrPixFmt::RGB) ? 3 : 4;

    if (srcFmt == dstFmt)
    {
        if (src != dst)
            std::memcpy(dst, src, pixels * static_cast<size_t>(dstC));
        return true;
    }

    if ((srcFmt == SrPixFmt::RGBA && dstFmt == SrPixFmt::BGRA) ||
        (srcFmt == SrPixFmt::BGRA && dstFmt == SrPixFmt::RGBA))
    {
        if (src == dst)
        {
            uint8_t* p = dst;
            for (size_t i = 0; i < pixels; ++i, p += 4)
            {
                const uint8_t tmp = p[0];
                p[0] = p[2];
                p[2] = tmp;
            }
        }
        else
        {
            uint8_t* d = dst;
            for (size_t i = 0; i < pixels; ++i, src += 4, d += 4)
            {
                d[0] = src[2];
                d[1] = src[1];
                d[2] = src[0];
                d[3] = src[3];
            }
        }
        return true;
    }

    if (src == dst)
        return false; // Channel count changes cannot safely run in-place

    if (srcFmt == SrPixFmt::RGB && dstFmt == SrPixFmt::RGBA)
    {
        uint8_t* d = dst;
        for (size_t i = 0; i < pixels; ++i, src += 3, d += 4)
        {
            d[0] = src[0];
            d[1] = src[1];
            d[2] = src[2];
            d[3] = 255;
        }
        return true;
    }

    if (srcFmt == SrPixFmt::RGB && dstFmt == SrPixFmt::BGRA)
    {
        uint8_t* d = dst;
        for (size_t i = 0; i < pixels; ++i, src += 3, d += 4)
        {
            d[0] = src[2];
            d[1] = src[1];
            d[2] = src[0];
            d[3] = 255;
        }
        return true;
    }

    if (dstFmt == SrPixFmt::RGB && srcC == 4)
    {
        const int idxR = (srcFmt == SrPixFmt::BGRA) ? 2 : 0;
        const int idxB = (srcFmt == SrPixFmt::BGRA) ? 0 : 2;
        uint8_t* d = dst;
        for (size_t i = 0; i < pixels; ++i, src += 4, d += 3)
        {
            const uint32_t a = src[3];
            d[0] = static_cast<uint8_t>((static_cast<uint32_t>(src[idxR]) * a + 127u) / 255u);
            d[1] = static_cast<uint8_t>((static_cast<uint32_t>(src[1]) * a + 127u) / 255u);
            d[2] = static_cast<uint8_t>((static_cast<uint32_t>(src[idxB]) * a + 127u) / 255u);
        }
        return true;
    }

    return false;
}

bool sr_image_is_grayscale(const Task& v)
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

bool sr_format_is_known_unsupported_save(const std::string& fmt)
{
#if !defined(SR_ENABLE_CODEC_AVIF) || !defined(SR_ENABLE_AVIF_ENCODE)
    if (!fmt.compare("avif"))
        return true;
#endif
#ifndef SR_ENABLE_CODEC_JXL
    if (!fmt.compare("jxl"))
        return true;
#endif
#ifndef SR_ENABLE_CODEC_TIFF
    if (!fmt.compare("tiff") || !fmt.compare("tif"))
        return true;
#endif
#ifndef SR_ENABLE_CODEC_OPENJPEG
    if (!fmt.compare("jp2") || !fmt.compare("j2k"))
        return true;
#endif
    return !fmt.compare("heic") || !fmt.compare("heif") ||
        !fmt.compare("psd") || !fmt.compare("pnm") ||
        !fmt.compare("ppm") || !fmt.compare("pgm") || !fmt.compare("pbm") ||
        !fmt.compare("cur");
}

static bool sr_normalize_pixel_format(const char* pixelFormat, std::string& out)
{
    out = pixelFormat ? pixelFormat : "auto";
    sr_ascii_tolower(out);
    return out == "auto" || out == "rgb" || out == "rgba" || out == "bgra" || out == "auto_bgra" || out == "auto_qt";
}

struct SrSliceSpec
{
    const std::vector<int>* order = nullptr;
    int reverseNum = 0;
    bool axisX = false;
    bool enabled = false;
};

static bool sr_apply_slices_mat(ncnn::Mat*& mat, const SrSliceSpec& spec, Task& v)
{
    if (!spec.enabled || !mat || mat->empty() || mat->dims != 2 || mat->w <= 0 || mat->h <= 0 || mat->elemsize == 0)
        return true;

    const bool hasCustomOrder = (spec.order != nullptr && !spec.order->empty());
    const int numSlices = hasCustomOrder ? static_cast<int>(spec.order->size()) : spec.reverseNum;
    if (numSlices <= 1)
        return true;

    const int width = mat->w;
    const int height = mat->h;
    const int totalDim = spec.axisX ? width : height;
    if (totalDim <= 1)
        return true;

    const int copyDim = totalDim / numSlices;
    if (copyDim <= 0)
        return true;

    ncnn::Mat* dst = new ncnn::Mat();
    dst->create(width, height, mat->elemsize, mat->elempack);
    if (dst->empty())
    {
        delete dst;
        v.err = "failed to allocate sliced image buffer";
        v.err_code = "oom";
        return false;
    }

    const size_t elemSize = static_cast<size_t>(mat->elemsize);
    const size_t rowBytes = static_cast<size_t>(width) * elemSize;
    const uint8_t* srcPtr = static_cast<const uint8_t*>(mat->data);
    uint8_t* dstPtr = static_cast<uint8_t*>(dst->data);

    if (!spec.axisX)
    {
        int dstY = 0;
        for (int dstIdx = 0; dstIdx < numSlices; ++dstIdx)
        {
            const int srcIdx = hasCustomOrder ? (*spec.order)[static_cast<size_t>(dstIdx)] : (numSlices - 1 - dstIdx);
            const int startY = srcIdx * copyDim;
            const int endY = (srcIdx == numSlices - 1) ? height : (srcIdx + 1) * copyDim;
            const int sliceH = endY - startY;
            if (sliceH <= 0)
                continue;
            std::memcpy(
                dstPtr + static_cast<size_t>(dstY) * rowBytes,
                srcPtr + static_cast<size_t>(startY) * rowBytes,
                static_cast<size_t>(sliceH) * rowBytes
            );
            dstY += sliceH;
        }
    }
    else
    {
        struct SliceCopySpan
        {
            size_t srcOffset;
            size_t dstOffset;
            size_t byteLen;
        };
        std::vector<SliceCopySpan> spans;
        spans.reserve(static_cast<size_t>(numSlices));
        int dstX = 0;
        for (int dstIdx = 0; dstIdx < numSlices; ++dstIdx)
        {
            const int srcIdx = hasCustomOrder ? (*spec.order)[static_cast<size_t>(dstIdx)] : (numSlices - 1 - dstIdx);
            const int startX = srcIdx * copyDim;
            const int endX = (srcIdx == numSlices - 1) ? width : (srcIdx + 1) * copyDim;
            const int sliceW = endX - startX;
            if (sliceW <= 0)
                continue;
            SliceCopySpan span;
            span.srcOffset = static_cast<size_t>(startX) * elemSize;
            span.dstOffset = static_cast<size_t>(dstX) * elemSize;
            span.byteLen = static_cast<size_t>(sliceW) * elemSize;
            spans.push_back(span);
            dstX += sliceW;
        }

        for (int y = 0; y < height; ++y)
        {
            const uint8_t* srcRow = srcPtr + static_cast<size_t>(y) * rowBytes;
            uint8_t* dstRow = dstPtr + static_cast<size_t>(y) * rowBytes;
            for (size_t s = 0; s < spans.size(); ++s)
            {
                std::memcpy(dstRow + spans[s].dstOffset, srcRow + spans[s].srcOffset, spans[s].byteLen);
            }
        }
    }

    mat->release();
    delete mat;
    mat = dst;
    return true;
}

static int sr_convert_impl(const unsigned char* data, unsigned int size, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride, int qualityOverride, const SrSliceSpec* sliceSpec)
{
    if (!sr_is_valid_quality_override(qualityOverride))
    {
        Task errTask;
        errTask.modelIndex = -1;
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
        errTask.modelIndex = -1;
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
    v.modelIndex = -1;
    v.toH = toH;
    v.toW = toW;
    sr_apply_task_quality(v, qualityOverride);
    v.avif_speed = sr_get_global_avif_speed();
    v.auto_transfom = (autoTransformOverride < 0) ? sr_get_global_auto_transform() : (autoTransformOverride != 0);
    v.save_format = saveFormat;
    v.first_frame_only = sr_format_is_single_frame(saveFormat);

    struct timespec decodeStart;
    timespec_get(&decodeStart, TIME_UTC);
    bool isSuc = to_load(v);
    v.update_decode_ms(decodeStart);
    v.fileDate = NULL;

    if (!isSuc)
    {
        if (v.err.empty())
            v.err = "decode picture error";
        if (v.err_code.empty() || v.err_code == "ok")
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
        v.isAnimated = v.isAnimated || (v.inImage.size() > 1);
        if (sr_format_is_single_frame(v.save_format) && v.inImage.size() > 1)
        {
            ncnn::Mat* firstFrame = v.inImage.front();
            v.inImage.pop_front();
            v.clear_in_image();
            v.inImage.push_back(firstFrame);
            if (v.inFrame.size() > 1)
                v.inFrame.resize(1);
        }
    }

    v.outImage = std::move(v.inImage);
    v.inImage.clear();

    if (sliceSpec && sliceSpec->enabled)
    {
        struct timespec procStart;
        timespec_get(&procStart, TIME_UTC);
        bool sliceSuc = true;
        for (std::list<ncnn::Mat*>::iterator it = v.outImage.begin(); it != v.outImage.end(); ++it)
        {
            if (!sr_apply_slices_mat(*it, *sliceSpec, v))
            {
                sliceSuc = false;
                break;
            }
        }
        v.update_proc_ms(procStart);
        if (!sliceSuc)
        {
            if (v.err.empty())
                v.err = "convert slices error";
            if (v.err_code.empty() || v.err_code == "ok")
                v.err_code = "oom";
            v.isSuc = false;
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
        if (v.err.empty())
            v.err = "encode picture error";
        if (v.err_code.empty() || v.err_code == "ok")
            v.err_code = "io_error";
        v.isSuc = false;
    }
    sr_fill_task_result(v, result, true);
    return 1;
}

int sr_convert(const unsigned char* data, unsigned int size, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride, int qualityOverride)
{
    return sr_convert_impl(data, size, format, toW, toH, result, autoTransformOverride, qualityOverride, nullptr);
}

int sr_convert_slices(const unsigned char* data, unsigned int size, const std::vector<int>& order, int reverseNum, const char* axis, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride, int qualityOverride)
{
    if (!sr_is_valid_quality_override(qualityOverride))
    {
        Task errTask;
        errTask.modelIndex = -1;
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
        errTask.modelIndex = -1;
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

    std::string axisStr = (axis && axis[0] != '\0') ? std::string(axis) : std::string("y");
    sr_ascii_tolower(axisStr);
    if (axisStr != "y" && axisStr != "x")
    {
        Task errTask;
        errTask.modelIndex = -1;
        errTask.isSuc = false;
        errTask.err = "invalid axis: expected 'y' or 'x'";
        errTask.err_code = "invalid_arg";
        sr_fill_task_result(errTask, result, true);
        return 1;
    }

    bool isIdentity = true;
    if (!order.empty())
    {
        if (order.size() > static_cast<size_t>(SR_MAX_RESIZE_DIM))
        {
            Task errTask;
            errTask.modelIndex = -1;
            errTask.isSuc = false;
            errTask.err = "slice count exceeds maximum supported limit";
            errTask.err_code = "invalid_arg";
            sr_fill_task_result(errTask, result, true);
            return 1;
        }
        const int n = static_cast<int>(order.size());
        std::vector<uint8_t> seen(order.size(), 0);
        for (int i = 0; i < n; ++i)
        {
            const int idx = order[static_cast<size_t>(i)];
            if (idx < 0 || idx >= n || seen[static_cast<size_t>(idx)])
            {
                Task errTask;
                errTask.modelIndex = -1;
                errTask.isSuc = false;
                errTask.err = "invalid slices: expected permutation of 0..N-1";
                errTask.err_code = "invalid_arg";
                sr_fill_task_result(errTask, result, true);
                return 1;
            }
            seen[static_cast<size_t>(idx)] = 1;
            if (idx != i)
                isIdentity = false;
        }
    }
    else
    {
        isIdentity = (reverseNum <= 1);
    }

    if (isIdentity && saveFormat.empty() && (toW == 0 || toH == 0) && qualityOverride < 0)
    {
        SrProbeResult probeRes;
        sr_probe(data, size, autoTransformOverride, probeRes);
        if (!probeRes.isSuc)
        {
            Task errTask;
            errTask.modelIndex = -1;
            errTask.isSuc = false;
            errTask.err = probeRes.err.empty() ? "decode picture error" : probeRes.err;
            errTask.err_code = (!probeRes.errorCode.empty() && probeRes.errorCode != "ok") ? probeRes.errorCode : "io_error";
            sr_fill_task_result(errTask, result, true);
            return 1;
        }

        const bool autoTransform = (autoTransformOverride < 0)
            ? sr_get_global_auto_transform()
            : (autoTransformOverride != 0);
        if (!(autoTransform && probeRes.orientation > 1))
        {
            result = SrTaskResult();
            void* copy = malloc(size);
            if (!copy)
            {
                Task errTask;
                errTask.modelIndex = -1;
                errTask.isSuc = false;
                errTask.err = "out of memory";
                errTask.err_code = "oom";
                sr_fill_task_result(errTask, result, true);
                return 1;
            }
            std::memcpy(copy, data, size);
            result.out = copy;
            result.outSize = static_cast<size_t>(size);
            result.format = probeRes.format;
            result.inFormat = probeRes.format;
            result.inWidth = probeRes.width;
            result.inHeight = probeRes.height;
            result.outWidth = probeRes.width;
            result.outHeight = probeRes.height;
            result.bitDepth = probeRes.bitDepth;
            result.modelIndex = -1;
            result.requestedModelIndex = -1;
            result.isAnimated = probeRes.isAnimated;
            result.callBack = 0;
            result.isSuc = true;
            result.errorCode = "ok";
            return 1;
        }
    }

    SrSliceSpec spec;
    spec.order = &order;
    spec.reverseNum = reverseNum;
    spec.axisX = (axisStr == "x");
    spec.enabled = !isIdentity;
    return sr_convert_impl(data, size, format, toW, toH, result, autoTransformOverride, qualityOverride, &spec);
}

int sr_decode_raw(const unsigned char* data, unsigned int size, int maxEdge, int autoTransformOverride, SrDecodeRawResult& result, int maxWidth, int maxHeight, const char* pixelFormat, int bitDepth)
{
    result = SrDecodeRawResult();
    if (!data || size == 0)
    {
        result.err = "invalid data";
        result.errorCode = "invalid_arg";
        result.isSuc = false;
        return 1;
    }

    if (bitDepth != 0 && bitDepth != 8 && bitDepth != 16)
    {
        result.err = "bitDepth must be 0, 8, or 16";
        result.errorCode = "invalid_arg";
        result.isSuc = false;
        return 1;
    }

    std::string reqPixelFmt;
    if (!sr_normalize_pixel_format(pixelFormat, reqPixelFmt))
    {
        result.err = "invalid pixelFormat";
        result.errorCode = "invalid_arg";
        result.isSuc = false;
        return 1;
    }

    Task v;
    v.id = 1;
    v.fileDate = const_cast<unsigned char*>(data);
    v.fileSize = static_cast<int>(size);
    v.callBack = 0;
    v.modelIndex = -1;
    v.auto_transfom = (autoTransformOverride < 0) ? sr_get_global_auto_transform() : (autoTransformOverride != 0);
    v.first_frame_only = true;
    v.decode_max_edge = maxEdge;
    v.decode_max_w = maxWidth;
    v.decode_max_h = maxHeight;

    bool isSuc = to_load(v);
    v.fileDate = NULL;

    if (!isSuc || v.inImage.empty() || !v.inImage.front() || v.inImage.front()->empty())
    {
        result.err = v.err.empty() ? "decode image error" : v.err;
        result.errorCode = (!v.err_code.empty() && v.err_code != "ok") ? v.err_code : "io_error";
        result.isSuc = false;
        v.clear_in_image();
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    const bool isAnimated = v.isAnimated || (v.inImage.size() > 1);
    // Keep only the first frame for raw preview decode
    ncnn::Mat* first = v.inImage.front();
    v.inImage.pop_front();
    v.clear_in_image();
    v.outImage.push_back(first);

    const int origW = (v.orig_width > 0) ? v.orig_width : first->w;
    const int origH = (v.orig_height > 0) ? v.orig_height : first->h;
    const bool decodedIs16 = sr_is_16bit_mat(*first);
    const int origBitDepth = (v.inBitDepth > 0) ? v.inBitDepth : (decodedIs16 ? 16 : (v.bitDepth > 0 ? v.bitDepth : 8));
    const int targetBitDepth = (bitDepth == 0) ? ((origBitDepth > 8 || decodedIs16) ? 16 : 8) : bitDepth;
    const std::string detectedFormat = v.load_format;

    double scale = 1.0;
    if (maxEdge > 0)
    {
        const int maxDim = std::max(origW, origH);
        if (maxDim > maxEdge)
            scale = std::min(scale, static_cast<double>(maxEdge) / static_cast<double>(maxDim));
    }
    if (maxWidth > 0 && origW > maxWidth)
        scale = std::min(scale, static_cast<double>(maxWidth) / static_cast<double>(origW));
    if (maxHeight > 0 && origH > maxHeight)
        scale = std::min(scale, static_cast<double>(maxHeight) / static_cast<double>(origH));

    if (scale < 1.0)
    {
        v.toW = static_cast<unsigned long>(std::max(1, static_cast<int>(std::lround(static_cast<double>(origW) * scale))));
        v.toH = static_cast<unsigned long>(std::max(1, static_cast<int>(std::lround(static_cast<double>(origH) * scale))));
        if (!check_to_resize(v))
        {
            result.err = v.err.empty() ? "failed to resize decoded image" : v.err;
            result.errorCode = (!v.err_code.empty() && v.err_code != "ok") ? v.err_code : "io_error";
            result.isSuc = false;
            v.clear_out_image();
            v.iccProfile.clear();
            return 1;
        }
    }

    if (targetBitDepth == 8)
    {
        if (!ensure_8bit_outimage(v) || v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        {
            result.err = "failed to convert decoded image to 8-bit";
            result.errorCode = "oom";
            result.isSuc = false;
            v.clear_out_image();
            v.iccProfile.clear();
            return 1;
        }
    }
    else
    {
        if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        {
            result.err = "decoded image buffer is empty";
            result.errorCode = "io_error";
            result.isSuc = false;
            v.clear_out_image();
            v.iccProfile.clear();
            return 1;
        }
        ncnn::Mat* srcMat = v.outImage.front();
        if (!sr_is_16bit_mat(*srcMat))
        {
            const int ch = srcMat->elempack;
            if (srcMat->w <= 0 || srcMat->h <= 0 || (ch != 3 && ch != 4))
            {
                result.err = "unsupported decoded channel count";
                result.errorCode = "unsupported";
                result.isSuc = false;
                v.clear_out_image();
                v.iccProfile.clear();
                return 1;
            }
            ncnn::Mat* dstMat = new ncnn::Mat();
            dstMat->create(srcMat->w, srcMat->h, static_cast<size_t>(ch) * 2u, ch);
            if (dstMat->empty())
            {
                delete dstMat;
                result.err = "failed to convert decoded image to 16-bit";
                result.errorCode = "oom";
                result.isSuc = false;
                v.clear_out_image();
                v.iccProfile.clear();
                return 1;
            }
            const uint8_t* src8 = static_cast<const uint8_t*>(srcMat->data);
            uint16_t* dst16 = static_cast<uint16_t*>(dstMat->data);
            const size_t totalSamples = static_cast<size_t>(srcMat->w) * static_cast<size_t>(srcMat->h) * static_cast<size_t>(ch);
            for (size_t i = 0; i < totalSamples; ++i)
                dst16[i] = static_cast<uint16_t>(static_cast<uint32_t>(src8[i]) * 257u);
            srcMat->release();
            delete srcMat;
            v.outImage.front() = dstMat;
        }
    }

    ncnn::Mat* outMat = v.outImage.front();
    const int outW = outMat->w;
    const int outH = outMat->h;
    const int srcC = outMat->elempack;
    if (outW <= 0 || outH <= 0 || (srcC != 3 && srcC != 4))
    {
        result.err = "unsupported decoded channel count";
        result.errorCode = "unsupported";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    // Convert wide-gamut embedded RGB ICC profiles (e.g. Display P3, Adobe RGB) to sRGB for display rendering
    if (!v.iccProfile.empty())
    {
        if (targetBitDepth == 16)
        {
            sr_convert_icc_to_srgb_u16(static_cast<uint16_t*>(outMat->data), outW, outH, srcC,
                                       v.iccProfile.data(), v.iccProfile.size());
        }
        else
        {
            sr_convert_icc_to_srgb_u8(static_cast<uint8_t*>(outMat->data), outW, outH, srcC,
                                      v.iccProfile.data(), v.iccProfile.size());
        }
    }

    std::string finalPixelFmt;
    int dstC = srcC;
    if (reqPixelFmt == "auto")
    {
        dstC = srcC;
        finalPixelFmt = (srcC == 4) ? "rgba" : "rgb";
    }
    else if (reqPixelFmt == "auto_bgra")
    {
        dstC = srcC;
        finalPixelFmt = (srcC == 4) ? "bgra" : "rgb";
    }
    else if (reqPixelFmt == "auto_qt")
    {
        if (targetBitDepth == 16)
        {
            // Align directly with Qt QImage::Format_RGBX64 / Format_RGBA64 (4-channel native uint16 RGBA)
            dstC = 4;
            finalPixelFmt = "rgba";
        }
        else
        {
            dstC = srcC;
            finalPixelFmt = (srcC == 4) ? "bgra" : "rgb";
        }
    }
    else if (reqPixelFmt == "rgb")
    {
        dstC = 3;
        finalPixelFmt = "rgb";
    }
    else if (reqPixelFmt == "rgba")
    {
        dstC = 4;
        finalPixelFmt = "rgba";
    }
    else // "bgra"
    {
        dstC = 4;
        finalPixelFmt = "bgra";
    }

    const size_t bytesPerSample = (targetBitDepth == 16) ? 2u : 1u;
    const size_t bytesPerPixel = static_cast<size_t>(dstC) * bytesPerSample;
    const size_t pixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    if (static_cast<size_t>(outH) > SIZE_MAX / static_cast<size_t>(outW) ||
        pixels > SIZE_MAX / bytesPerPixel)
    {
        result.err = "decoded raw image size overflow";
        result.errorCode = "oom";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    const size_t outBytes = pixels * bytesPerPixel;
    uint8_t* outBuf = static_cast<uint8_t*>(malloc(outBytes));
    if (!outBuf)
    {
        result.err = "out of memory allocating decoded raw buffer";
        result.errorCode = "oom";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    if (targetBitDepth == 16)
    {
        const uint16_t* src = static_cast<const uint16_t*>(outMat->data);
        uint16_t* d = reinterpret_cast<uint16_t*>(outBuf);
        if ((srcC == 3 && finalPixelFmt == "rgb") || (srcC == 4 && finalPixelFmt == "rgba"))
        {
            std::memcpy(outBuf, src, outBytes);
        }
        else if (srcC == 4 && finalPixelFmt == "bgra")
        {
            for (size_t p = 0; p < pixels; ++p, src += 4, d += 4)
            {
                d[0] = src[2];
                d[1] = src[1];
                d[2] = src[0];
                d[3] = src[3];
            }
        }
        else if (srcC == 3 && finalPixelFmt == "rgba")
        {
            for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
            {
                d[0] = src[0];
                d[1] = src[1];
                d[2] = src[2];
                d[3] = 65535u;
            }
        }
        else if (srcC == 3 && finalPixelFmt == "bgra")
        {
            for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
            {
                d[0] = src[2];
                d[1] = src[1];
                d[2] = src[0];
                d[3] = 65535u;
            }
        }
        else // srcC == 4 && finalPixelFmt == "rgb"
        {
            for (size_t p = 0; p < pixels; ++p, src += 4, d += 3)
            {
                const uint64_t a = src[3];
                d[0] = static_cast<uint16_t>((static_cast<uint64_t>(src[0]) * a + 32767ULL) / 65535ULL);
                d[1] = static_cast<uint16_t>((static_cast<uint64_t>(src[1]) * a + 32767ULL) / 65535ULL);
                d[2] = static_cast<uint16_t>((static_cast<uint64_t>(src[2]) * a + 32767ULL) / 65535ULL);
            }
        }
    }
    else
    {
        const uint8_t* src = static_cast<const uint8_t*>(outMat->data);
        if (srcC == 3 && finalPixelFmt == "rgb")
        {
            std::memcpy(outBuf, src, outBytes);
        }
        else if (srcC == 4 && finalPixelFmt == "rgba")
        {
            std::memcpy(outBuf, src, outBytes);
        }
        else if (srcC == 4 && finalPixelFmt == "bgra")
        {
            uint8_t* d = outBuf;
            for (size_t p = 0; p < pixels; ++p, src += 4, d += 4)
            {
                d[0] = src[2];
                d[1] = src[1];
                d[2] = src[0];
                d[3] = src[3];
            }
        }
        else if (srcC == 3 && finalPixelFmt == "rgba")
        {
            uint8_t* d = outBuf;
            for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
            {
                d[0] = src[0];
                d[1] = src[1];
                d[2] = src[2];
                d[3] = 255;
            }
        }
        else if (srcC == 3 && finalPixelFmt == "bgra")
        {
            uint8_t* d = outBuf;
            for (size_t p = 0; p < pixels; ++p, src += 3, d += 4)
            {
                d[0] = src[2];
                d[1] = src[1];
                d[2] = src[0];
                d[3] = 255;
            }
        }
        else // srcC == 4 && finalPixelFmt == "rgb"
        {
            uint8_t* d = outBuf;
            for (size_t p = 0; p < pixels; ++p, src += 4, d += 3)
            {
                const uint32_t a = src[3];
                d[0] = static_cast<uint8_t>((static_cast<uint32_t>(src[0]) * a + 127u) / 255u);
                d[1] = static_cast<uint8_t>((static_cast<uint32_t>(src[1]) * a + 127u) / 255u);
                d[2] = static_cast<uint8_t>((static_cast<uint32_t>(src[2]) * a + 127u) / 255u);
            }
        }
    }

    v.clear_out_image();
    v.iccProfile.clear();

    result.data = outBuf;
    result.dataSize = outBytes;
    result.width = outW;
    result.height = outH;
    result.channels = dstC;
    result.pixelFormat = finalPixelFmt;
    result.origWidth = origW;
    result.origHeight = origH;
    result.bitDepth = origBitDepth;
    result.outBitDepth = targetBitDepth;
    result.hasAlpha = (srcC == 4);
    result.format = detectedFormat;
    result.isAnimated = isAnimated;
    result.err.clear();
    result.errorCode = "ok";
    result.isSuc = true;
    return 1;
}
