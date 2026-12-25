#include "sr_codec.h"
#include "sr_internal.h"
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
        !fmt.compare("bmp") || !fmt.compare("apng") || !fmt.compare("jxl")
#ifdef SR_ENABLE_AVIF_ENCODE
        || !fmt.compare("avif")
#endif
        ;
}

bool sr_format_is_single_frame(const std::string& fmt)
{
    return !fmt.compare("jpg") || !fmt.compare("jpeg") ||
        !fmt.compare("png") || !fmt.compare("bmp");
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
    else if (reqPixelFmt == "auto_bgra")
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
    return !fmt.compare("gif") || !fmt.compare("avif");
}

static bool sr_normalize_pixel_format(const char* pixelFormat, std::string& out)
{
    out = pixelFormat ? pixelFormat : "auto";
    sr_ascii_tolower(out);
    return out == "auto" || out == "rgb" || out == "rgba" || out == "bgra" || out == "auto_bgra";
}

int sr_convert(const unsigned char* data, unsigned int size, const char* format, unsigned long toW, unsigned long toH, SrTaskResult& result, int autoTransformOverride)
{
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
            errTask.err = (saveFormat == "avif") ? "avif encoding is not enabled" : "gif encoding is not supported";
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
    v.webp_quality = sr_get_global_webp_quality();
    v.avif_quality = sr_get_global_avif_quality();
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

int sr_decode_raw(const unsigned char* data, unsigned int size, int maxEdge, int autoTransformOverride, SrDecodeRawResult& result, int maxWidth, int maxHeight, const char* pixelFormat)
{
    result = SrDecodeRawResult();
    if (!data || size == 0)
    {
        result.err = "invalid data";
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
    const int origBitDepth = (v.inBitDepth > 0) ? v.inBitDepth : (sr_is_16bit_mat(*first) ? 16 : (v.bitDepth > 0 ? v.bitDepth : 8));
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

    if (!ensure_8bit_outimage(v) || v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
    {
        result.err = "failed to convert decoded image to 8-bit";
        result.errorCode = "oom";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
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
        sr_convert_icc_to_srgb_u8(static_cast<uint8_t*>(outMat->data), outW, outH, srcC,
                                  v.iccProfile.data(), v.iccProfile.size());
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

    const size_t pixels = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    if (static_cast<size_t>(outH) > SIZE_MAX / static_cast<size_t>(outW) ||
        pixels > SIZE_MAX / static_cast<size_t>(dstC))
    {
        result.err = "decoded raw image size overflow";
        result.errorCode = "oom";
        result.isSuc = false;
        v.clear_out_image();
        v.iccProfile.clear();
        return 1;
    }

    const size_t outBytes = pixels * static_cast<size_t>(dstC);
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
    result.format = detectedFormat;
    result.isAnimated = isAnimated;
    result.err.clear();
    result.errorCode = "ok";
    result.isSuc = true;
    return 1;
}
