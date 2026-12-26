#ifndef TIFF_IMAGE_H
#define TIFF_IMAGE_H

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <tiffio.h>

#include "sr_main.h"
#include "sr_probe.h"
#include "common_image.h"

static inline bool sr_is_tiff_signature(const uint8_t* data, size_t size)
{
    if (!data || size < 4)
        return false;
    // Classic TIFF: II 42 (LE) or MM 42 (BE); BigTIFF: II 43 (LE) or MM 43 (BE)
    if (data[0] == 'I' && data[1] == 'I' && ((data[2] == 42 && data[3] == 0) || (data[2] == 43 && data[3] == 0)))
        return true;
    if (data[0] == 'M' && data[1] == 'M' && ((data[2] == 0 && data[3] == 42) || (data[2] == 0 && data[3] == 43)))
        return true;
    return false;
}

struct SrTiffMemRead
{
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
};

struct SrTiffMemWrite
{
    std::vector<uint8_t> buf;
    size_t pos = 0;
    bool failed = false;
};

static tmsize_t sr_tiff_read_proc(thandle_t handle, void* dst, tmsize_t count)
{
    SrTiffMemRead* ctx = static_cast<SrTiffMemRead*>(handle);
    if (!ctx || !dst || count < 0)
        return -1;
    if (ctx->pos >= ctx->size)
        return 0;
    size_t avail = ctx->size - ctx->pos;
    size_t toRead = std::min(avail, static_cast<size_t>(count));
    std::memcpy(dst, ctx->data + ctx->pos, toRead);
    ctx->pos += toRead;
    return static_cast<tmsize_t>(toRead);
}

static tmsize_t sr_tiff_dummy_write_proc(thandle_t, void*, tmsize_t)
{
    return -1;
}

static toff_t sr_tiff_read_seek_proc(thandle_t handle, toff_t off, int whence)
{
    SrTiffMemRead* ctx = static_cast<SrTiffMemRead*>(handle);
    if (!ctx)
        return static_cast<toff_t>(-1);
    int64_t newPos = 0;
    if (whence == SEEK_SET)
        newPos = static_cast<int64_t>(off);
    else if (whence == SEEK_CUR)
        newPos = static_cast<int64_t>(ctx->pos) + static_cast<int64_t>(off);
    else if (whence == SEEK_END)
        newPos = static_cast<int64_t>(ctx->size) + static_cast<int64_t>(off);
    else
        return static_cast<toff_t>(-1);

    if (newPos < 0)
        return static_cast<toff_t>(-1);
    ctx->pos = static_cast<size_t>(newPos);
    return static_cast<toff_t>(ctx->pos);
}

static int sr_tiff_close_proc(thandle_t)
{
    return 0;
}

static toff_t sr_tiff_read_size_proc(thandle_t handle)
{
    SrTiffMemRead* ctx = static_cast<SrTiffMemRead*>(handle);
    return ctx ? static_cast<toff_t>(ctx->size) : 0;
}

static int sr_tiff_map_proc(thandle_t, void**, toff_t*)
{
    return 0;
}

static void sr_tiff_unmap_proc(thandle_t, void*, toff_t)
{
}

static tmsize_t sr_tiff_write_read_proc(thandle_t handle, void* dst, tmsize_t count)
{
    SrTiffMemWrite* ctx = static_cast<SrTiffMemWrite*>(handle);
    if (!ctx || !dst || count < 0 || ctx->pos >= ctx->buf.size())
        return 0;
    size_t avail = ctx->buf.size() - ctx->pos;
    size_t toRead = std::min(avail, static_cast<size_t>(count));
    std::memcpy(dst, ctx->buf.data() + ctx->pos, toRead);
    ctx->pos += toRead;
    return static_cast<tmsize_t>(toRead);
}

static tmsize_t sr_tiff_write_proc(thandle_t handle, void* src, tmsize_t count)
{
    SrTiffMemWrite* ctx = static_cast<SrTiffMemWrite*>(handle);
    if (!ctx || !src || count < 0 || ctx->failed)
        return -1;
    const size_t n = static_cast<size_t>(count);
    if (n > static_cast<size_t>(INT_MAX) || ctx->pos > static_cast<size_t>(INT_MAX) - n)
    {
        ctx->failed = true;
        return -1;
    }
    const size_t endPos = ctx->pos + n;
    if (endPos > ctx->buf.size())
    {
        try
        {
            ctx->buf.resize(endPos);
        }
        catch (...)
        {
            ctx->failed = true;
            return -1;
        }
    }
    std::memcpy(ctx->buf.data() + ctx->pos, src, n);
    ctx->pos = endPos;
    return count;
}

static toff_t sr_tiff_write_seek_proc(thandle_t handle, toff_t off, int whence)
{
    SrTiffMemWrite* ctx = static_cast<SrTiffMemWrite*>(handle);
    if (!ctx || ctx->failed)
        return static_cast<toff_t>(-1);
    int64_t newPos = 0;
    if (whence == SEEK_SET)
        newPos = static_cast<int64_t>(off);
    else if (whence == SEEK_CUR)
        newPos = static_cast<int64_t>(ctx->pos) + static_cast<int64_t>(off);
    else if (whence == SEEK_END)
        newPos = static_cast<int64_t>(ctx->buf.size()) + static_cast<int64_t>(off);
    else
        return static_cast<toff_t>(-1);

    if (newPos < 0 || newPos > static_cast<int64_t>(INT_MAX))
        return static_cast<toff_t>(-1);
    ctx->pos = static_cast<size_t>(newPos);
    return static_cast<toff_t>(ctx->pos);
}

static toff_t sr_tiff_write_size_proc(thandle_t handle)
{
    SrTiffMemWrite* ctx = static_cast<SrTiffMemWrite*>(handle);
    return ctx ? static_cast<toff_t>(ctx->buf.size()) : 0;
}

static int sr_tiff_silent_error_handler(TIFF*, void* user_data, const char*, const char* fmt, va_list ap)
{
    if (user_data)
    {
        std::string* errStr = static_cast<std::string*>(user_data);
        if (errStr->empty() && fmt)
        {
            char msg[256];
            vsnprintf(msg, sizeof(msg), fmt, ap);
            *errStr = msg;
        }
    }
    return 1; // Suppress default stderr handler
}

static int sr_tiff_silent_warning_handler(TIFF*, void*, const char*, const char*, va_list)
{
    return 1;
}

static inline TIFF* sr_tiff_open_mem_read(SrTiffMemRead& ctx, std::string& lastErr)
{
    TIFFOpenOptions* opts = TIFFOpenOptionsAlloc();
    if (!opts)
        return nullptr;
    TIFFOpenOptionsSetErrorHandlerExtR(opts, sr_tiff_silent_error_handler, &lastErr);
    TIFFOpenOptionsSetWarningHandlerExtR(opts, sr_tiff_silent_warning_handler, nullptr);
    TIFFOpenOptionsSetMaxSingleMemAlloc(opts, 512 * 1024 * 1024);

    TIFF* tif = TIFFClientOpenExt(
        "mem.tiff", "rm",
        &ctx,
        sr_tiff_read_proc,
        sr_tiff_dummy_write_proc,
        sr_tiff_read_seek_proc,
        sr_tiff_close_proc,
        sr_tiff_read_size_proc,
        sr_tiff_map_proc,
        sr_tiff_unmap_proc,
        opts);
    TIFFOpenOptionsFree(opts);
    return tif;
}

static inline TIFF* sr_tiff_open_mem_write(SrTiffMemWrite& ctx, std::string& lastErr)
{
    TIFFOpenOptions* opts = TIFFOpenOptionsAlloc();
    if (!opts)
        return nullptr;
    TIFFOpenOptionsSetErrorHandlerExtR(opts, sr_tiff_silent_error_handler, &lastErr);
    TIFFOpenOptionsSetWarningHandlerExtR(opts, sr_tiff_silent_warning_handler, nullptr);

    TIFF* tif = TIFFClientOpenExt(
        "mem.tiff", "wm",
        &ctx,
        sr_tiff_write_read_proc,
        sr_tiff_write_proc,
        sr_tiff_write_seek_proc,
        sr_tiff_close_proc,
        sr_tiff_write_size_proc,
        sr_tiff_map_proc,
        sr_tiff_unmap_proc,
        opts);
    TIFFOpenOptionsFree(opts);
    return tif;
}

static inline bool sr_tiff_has_alpha_tag(TIFF* tif, uint16_t photometric, uint16_t spp, bool& isAssocAlpha)
{
    isAssocAlpha = false;
    uint16_t extraCount = 0;
    uint16_t* extraTypes = nullptr;
    if (TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &extraCount, &extraTypes) && extraCount > 0 && extraTypes)
    {
        if (extraTypes[0] == EXTRASAMPLE_ASSOCALPHA)
        {
            isAssocAlpha = true;
            return true;
        }
        if (extraTypes[0] == EXTRASAMPLE_UNASSALPHA)
        {
            isAssocAlpha = false;
            return true;
        }
        // Unspecified extra sample: treat as alpha when RGB+1 or Gray+1
        if ((photometric == PHOTOMETRIC_RGB && spp == 4) ||
            ((photometric == PHOTOMETRIC_MINISBLACK || photometric == PHOTOMETRIC_MINISWHITE) && spp == 2))
        {
            return true;
        }
    }
    if (photometric == PHOTOMETRIC_RGB && spp == 4)
        return true;
    if ((photometric == PHOTOMETRIC_MINISBLACK || photometric == PHOTOMETRIC_MINISWHITE) && spp == 2)
        return true;
    return false;
}

static inline bool probe_tiff(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    if (!sr_is_tiff_signature(data, size))
        return false;
    matched_sig = true;

    SrTiffMemRead ctx;
    ctx.data = data;
    ctx.size = size;
    ctx.pos = 0;
    std::string tiffErr;
    TIFF* tif = sr_tiff_open_mem_read(ctx, tiffErr);
    if (!tif)
    {
        out.err = tiffErr.empty() ? "failed to open tiff header" : tiffErr;
        out.errorCode = "io_error";
        return false;
    }

    uint32_t w = 0, h = 0;
    uint16_t bps = 8, spp = 1, photometric = PHOTOMETRIC_MINISBLACK, orient = ORIENTATION_TOPLEFT;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    TIFFGetFieldDefaulted(tif, TIFFTAG_ORIENTATION, &orient);

    bool isAssoc = false;
    bool hasAlpha = sr_tiff_has_alpha_tag(tif, photometric, spp, isAssoc);
    TIFFClose(tif);

    if (w == 0 || h == 0 || w > static_cast<uint32_t>(INT_MAX) || h > static_cast<uint32_t>(INT_MAX))
    {
        out.err = "invalid tiff dimensions";
        out.errorCode = "io_error";
        return false;
    }

    out.format = "tiff";
    out.origWidth = static_cast<int>(w);
    out.origHeight = static_cast<int>(h);
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = hasAlpha;
    out.bitDepth = (bps > 8) ? ((bps <= 16) ? static_cast<int>(bps) : 16) : 8;
    out.loopCount = 1;
    out.orientation = (orient >= 1 && orient <= 8) ? static_cast<int>(orient) : 1;
    return true;
}

static inline bool load_tiff(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* data = static_cast<const uint8_t*>(v.fileDate);
    const size_t size = static_cast<size_t>(v.fileSize);
    if (!sr_is_tiff_signature(data, size))
        return false;

    SrTiffMemRead ctx;
    ctx.data = data;
    ctx.size = size;
    ctx.pos = 0;
    std::string tiffErr;
    TIFF* tif = sr_tiff_open_mem_read(ctx, tiffErr);
    if (!tif)
    {
        v.err = tiffErr.empty() ? "failed to open tiff image" : tiffErr;
        v.err_code = "io_error";
        return false;
    }

    uint32_t w = 0, h = 0;
    uint16_t bps = 8, spp = 1, photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t planar = PLANARCONFIG_CONTIG, sampleFmt = SAMPLEFORMAT_UINT, orient = ORIENTATION_TOPLEFT;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &sampleFmt);
    TIFFGetFieldDefaulted(tif, TIFFTAG_ORIENTATION, &orient);

    if (w == 0 || h == 0 || !sr_check_decode_dims(static_cast<uint64_t>(w), static_cast<uint64_t>(h), v.err, v.err_code))
    {
        TIFFClose(tif);
        if (v.err.empty())
        {
            v.err = "invalid tiff dimensions";
            v.err_code = "io_error";
        }
        return false;
    }

    const int orientation = (orient >= 1 && orient <= 8) ? static_cast<int>(orient) : 1;
    bool isAssocAlpha = false;
    const bool hasAlpha = sr_tiff_has_alpha_tag(tif, photometric, spp, isAssocAlpha);
    const int outCh = hasAlpha ? 4 : 3;

    // Extract ICC profile if present
    uint32_t iccLen = 0;
    void* iccData = nullptr;
    if (TIFFGetField(tif, TIFFTAG_ICCPROFILE, &iccLen, &iccData) && iccData && iccLen > 0 && iccLen <= 16u * 1024u * 1024u)
    {
        const uint8_t* iccBytes = static_cast<const uint8_t*>(iccData);
        if (sr_is_valid_rgb_icc(iccBytes, static_cast<size_t>(iccLen)))
            v.iccProfile.assign(iccBytes, iccBytes + iccLen);
    }

    ncnn::Mat* mat = nullptr;
    bool decoded = false;
    int outBitDepth = 8;

    // Direct scanline path for non-tiled 8-bit or 16-bit unsigned RGB / Grayscale TIFFs
    // Preserves 16-bit precision and exact unassociated alpha without premultiplication loss.
    const bool isStandardPhotometric = (photometric == PHOTOMETRIC_RGB ||
                                        photometric == PHOTOMETRIC_MINISBLACK ||
                                        photometric == PHOTOMETRIC_MINISWHITE);
    const bool isStandardSpp =
        (photometric == PHOTOMETRIC_RGB && (spp == 3 || spp == 4)) ||
        ((photometric == PHOTOMETRIC_MINISBLACK || photometric == PHOTOMETRIC_MINISWHITE) && (spp == 1 || spp == 2));

    if (!TIFFIsTiled(tif) && planar == PLANARCONFIG_CONTIG &&
        (bps == 8 || bps == 16) && (sampleFmt == SAMPLEFORMAT_UINT || sampleFmt == 0) &&
        isStandardPhotometric && isStandardSpp)
    {
        const tmsize_t scanlineBytes = TIFFScanlineSize(tif);
        const size_t minRowBytes = static_cast<size_t>(w) * static_cast<size_t>(spp) * static_cast<size_t>(bps / 8);
        if (scanlineBytes > 0 && static_cast<size_t>(scanlineBytes) >= minRowBytes)
        {
            std::vector<uint8_t> rowBuf(static_cast<size_t>(scanlineBytes));
            const size_t elemBytes = static_cast<size_t>(outCh) * static_cast<size_t>(bps / 8);
            mat = new ncnn::Mat();
            mat->create(static_cast<int>(w), static_cast<int>(h), elemBytes, outCh);
            if (mat->empty())
            {
                delete mat;
                mat = nullptr;
                TIFFClose(tif);
                v.err = "failed to allocate tiff image buffer";
                v.err_code = "oom";
                return false;
            }

            bool scanOk = true;
            const bool invertGray = (photometric == PHOTOMETRIC_MINISWHITE);
            for (uint32_t y = 0; y < h; ++y)
            {
                if (TIFFReadScanline(tif, rowBuf.data(), y, 0) < 0)
                {
                    scanOk = false;
                    break;
                }

                if (bps == 8)
                {
                    const uint8_t* src = rowBuf.data();
                    uint8_t* dst = static_cast<uint8_t*>(mat->data) + static_cast<size_t>(y) * static_cast<size_t>(w) * static_cast<size_t>(outCh);
                    if (photometric == PHOTOMETRIC_RGB && spp == 3)
                    {
                        std::memcpy(dst, src, static_cast<size_t>(w) * 3u);
                    }
                    else if (photometric == PHOTOMETRIC_RGB && spp == 4)
                    {
                        if (!isAssocAlpha)
                        {
                            std::memcpy(dst, src, static_cast<size_t>(w) * 4u);
                        }
                        else
                        {
                            for (uint32_t x = 0; x < w; ++x)
                            {
                                uint8_t a = src[x * 4 + 3];
                                if (a == 0)
                                {
                                    dst[x * 4 + 0] = 0;
                                    dst[x * 4 + 1] = 0;
                                    dst[x * 4 + 2] = 0;
                                    dst[x * 4 + 3] = 0;
                                }
                                else if (a == 255)
                                {
                                    dst[x * 4 + 0] = src[x * 4 + 0];
                                    dst[x * 4 + 1] = src[x * 4 + 1];
                                    dst[x * 4 + 2] = src[x * 4 + 2];
                                    dst[x * 4 + 3] = 255;
                                }
                                else
                                {
                                    dst[x * 4 + 0] = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(src[x * 4 + 0]) * 255u + a / 2u) / a));
                                    dst[x * 4 + 1] = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(src[x * 4 + 1]) * 255u + a / 2u) / a));
                                    dst[x * 4 + 2] = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(src[x * 4 + 2]) * 255u + a / 2u) / a));
                                    dst[x * 4 + 3] = a;
                                }
                            }
                        }
                    }
                    else if (spp == 1)
                    {
                        for (uint32_t x = 0; x < w; ++x)
                        {
                            uint8_t g = invertGray ? static_cast<uint8_t>(255u - src[x]) : src[x];
                            dst[x * 3 + 0] = g;
                            dst[x * 3 + 1] = g;
                            dst[x * 3 + 2] = g;
                        }
                    }
                    else // gray + alpha (spp == 2)
                    {
                        for (uint32_t x = 0; x < w; ++x)
                        {
                            uint8_t g = invertGray ? static_cast<uint8_t>(255u - src[x * 2 + 0]) : src[x * 2 + 0];
                            uint8_t a = src[x * 2 + 1];
                            if (isAssocAlpha && a > 0 && a < 255)
                                g = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(g) * 255u + a / 2u) / a));
                            dst[x * 4 + 0] = g;
                            dst[x * 4 + 1] = g;
                            dst[x * 4 + 2] = g;
                            dst[x * 4 + 3] = a;
                        }
                    }
                }
                else // bps == 16
                {
                    const uint16_t* src = reinterpret_cast<const uint16_t*>(rowBuf.data());
                    uint16_t* dst = static_cast<uint16_t*>(mat->data) + static_cast<size_t>(y) * static_cast<size_t>(w) * static_cast<size_t>(outCh);
                    if (photometric == PHOTOMETRIC_RGB && spp == 3)
                    {
                        std::memcpy(dst, src, static_cast<size_t>(w) * 3u * sizeof(uint16_t));
                    }
                    else if (photometric == PHOTOMETRIC_RGB && spp == 4)
                    {
                        if (!isAssocAlpha)
                        {
                            std::memcpy(dst, src, static_cast<size_t>(w) * 4u * sizeof(uint16_t));
                        }
                        else
                        {
                            for (uint32_t x = 0; x < w; ++x)
                            {
                                uint16_t a = src[x * 4 + 3];
                                if (a == 0)
                                {
                                    dst[x * 4 + 0] = 0;
                                    dst[x * 4 + 1] = 0;
                                    dst[x * 4 + 2] = 0;
                                    dst[x * 4 + 3] = 0;
                                }
                                else if (a == 65535)
                                {
                                    dst[x * 4 + 0] = src[x * 4 + 0];
                                    dst[x * 4 + 1] = src[x * 4 + 1];
                                    dst[x * 4 + 2] = src[x * 4 + 2];
                                    dst[x * 4 + 3] = 65535;
                                }
                                else
                                {
                                    dst[x * 4 + 0] = static_cast<uint16_t>(std::min<uint64_t>(65535ULL, (static_cast<uint64_t>(src[x * 4 + 0]) * 65535ULL + a / 2u) / a));
                                    dst[x * 4 + 1] = static_cast<uint16_t>(std::min<uint64_t>(65535ULL, (static_cast<uint64_t>(src[x * 4 + 1]) * 65535ULL + a / 2u) / a));
                                    dst[x * 4 + 2] = static_cast<uint16_t>(std::min<uint64_t>(65535ULL, (static_cast<uint64_t>(src[x * 4 + 2]) * 65535ULL + a / 2u) / a));
                                    dst[x * 4 + 3] = a;
                                }
                            }
                        }
                    }
                    else if (spp == 1)
                    {
                        for (uint32_t x = 0; x < w; ++x)
                        {
                            uint16_t g = invertGray ? static_cast<uint16_t>(65535u - src[x]) : src[x];
                            dst[x * 3 + 0] = g;
                            dst[x * 3 + 1] = g;
                            dst[x * 3 + 2] = g;
                        }
                    }
                    else // gray + alpha (spp == 2)
                    {
                        for (uint32_t x = 0; x < w; ++x)
                        {
                            uint16_t g = invertGray ? static_cast<uint16_t>(65535u - src[x * 2 + 0]) : src[x * 2 + 0];
                            uint16_t a = src[x * 2 + 1];
                            if (isAssocAlpha && a > 0 && a < 65535)
                                g = static_cast<uint16_t>(std::min<uint64_t>(65535ULL, (static_cast<uint64_t>(g) * 65535ULL + a / 2u) / a));
                            dst[x * 4 + 0] = g;
                            dst[x * 4 + 1] = g;
                            dst[x * 4 + 2] = g;
                            dst[x * 4 + 3] = a;
                        }
                    }
                }
            }

            if (scanOk)
            {
                decoded = true;
                outBitDepth = static_cast<int>(bps);
            }
            else
            {
                delete mat;
                mat = nullptr;
            }
        }
    }

    // General fallback via TIFFReadRGBAImageOriented (handles tiled, YCbCr, JPEG, CMYK, Palette, planar, <8-bit, etc.)
    if (!decoded)
    {
        const uint64_t pixelCount = static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
        if (pixelCount > static_cast<uint64_t>(SIZE_MAX / sizeof(uint32_t)))
        {
            TIFFClose(tif);
            v.err = "tiff raster exceeds memory limit";
            v.err_code = "oom";
            return false;
        }
        std::vector<uint32_t> raster;
        try
        {
            raster.resize(static_cast<size_t>(pixelCount));
        }
        catch (...)
        {
            TIFFClose(tif);
            v.err = "failed to allocate tiff rgba raster";
            v.err_code = "oom";
            return false;
        }

        // Passing the TIFF's own orientation as req_orientation yields raw stored pixel order (flip == 0),
        // letting apply_orientation() consistently handle all 8 EXIF orientations below.
        if (!TIFFReadRGBAImageOriented(tif, w, h, raster.data(), orientation, 0))
        {
            TIFFClose(tif);
            v.err = tiffErr.empty() ? "failed to decode tiff image" : tiffErr;
            v.err_code = "io_error";
            return false;
        }

        mat = new ncnn::Mat();
        mat->create(static_cast<int>(w), static_cast<int>(h), static_cast<size_t>(outCh), outCh);
        if (mat->empty())
        {
            delete mat;
            TIFFClose(tif);
            v.err = "failed to allocate tiff output buffer";
            v.err_code = "oom";
            return false;
        }

        uint8_t* dst = static_cast<uint8_t*>(mat->data);
        for (size_t i = 0; i < static_cast<size_t>(pixelCount); ++i)
        {
            uint32_t px = raster[i];
            uint8_t r = static_cast<uint8_t>(TIFFGetR(px));
            uint8_t g = static_cast<uint8_t>(TIFFGetG(px));
            uint8_t b = static_cast<uint8_t>(TIFFGetB(px));
            uint8_t a = static_cast<uint8_t>(TIFFGetA(px));
            if (outCh == 4)
            {
                // TIFFReadRGBAImage premultiplies alpha when alpha is present
                if (a > 0 && a < 255)
                {
                    r = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(r) * 255u + a / 2u) / a));
                    g = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(g) * 255u + a / 2u) / a));
                    b = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(b) * 255u + a / 2u) / a));
                }
                dst[i * 4 + 0] = r;
                dst[i * 4 + 1] = g;
                dst[i * 4 + 2] = b;
                dst[i * 4 + 3] = a;
            }
            else
            {
                dst[i * 3 + 0] = r;
                dst[i * 3 + 1] = g;
                dst[i * 3 + 2] = b;
            }
        }
        outBitDepth = 8;
    }

    TIFFClose(tif);

    if (v.auto_transfom && orientation != 1)
    {
        const bool swapWH = (orientation >= 5 && orientation <= 8);
        const int nw = swapWH ? mat->h : mat->w;
        const int nh = swapWH ? mat->w : mat->h;
        ncnn::Mat* rotMat = new ncnn::Mat();
        rotMat->create(nw, nh, mat->elemsize, mat->elempack);
        if (rotMat->empty())
        {
            delete rotMat;
            delete mat;
            v.err = "failed to apply tiff orientation";
            v.err_code = "oom";
            return false;
        }
        int outW = nw, outH = nh;
        if (!apply_orientation_into(
                static_cast<const uint8_t*>(mat->data),
                static_cast<uint8_t*>(rotMat->data),
                mat->w, mat->h, outW, outH,
                static_cast<int>(mat->elemsize), orientation))
        {
            delete rotMat;
            delete mat;
            v.err = "failed to apply tiff orientation";
            v.err_code = "io_error";
            return false;
        }
        delete mat;
        mat = rotMat;
    }

    v.inImage.push_back(mat);
    v.inFrame.push_back(100);
    v.bitDepth = outBitDepth;
    v.inBitDepth = (bps > 8 && bps <= 16) ? static_cast<int>(bps) : 8;
    v.isAnimated = false;
    v.loop_count = 1;
    v.load_format = "tiff";
    if (v.save_format.empty())
        v.save_format = "tiff";
    return true;
}

static inline bool tiff_save(Task& v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;

    ncnn::Mat& outimage = *v.outImage.front();
    const int w = outimage.w;
    const int h = outimage.h;
    const int ch = outimage.elempack;
    if (w <= 0 || h <= 0 || (ch != 3 && ch != 4))
        return false;

    const bool is16 = sr_is_16bit_mat(outimage);
    const uint16_t bps = is16 ? 16 : 8;
    const size_t rowBytes = static_cast<size_t>(w) * static_cast<size_t>(ch) * static_cast<size_t>(bps / 8);

    SrTiffMemWrite ctx;
    std::string tiffErr;
    TIFF* tif = sr_tiff_open_mem_write(ctx, tiffErr);
    if (!tif)
    {
        v.err = tiffErr.empty() ? "failed to open tiff memory writer" : tiffErr;
        v.err_code = "io_error";
        return false;
    }

    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(w));
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(h));
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(ch));
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    if (ch == 4)
    {
        uint16_t extra = EXTRASAMPLE_UNASSALPHA;
        TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, static_cast<uint16_t>(1), &extra);
    }
    if (!v.iccProfile.empty() && v.iccProfile.size() <= static_cast<size_t>(UINT32_MAX))
    {
        TIFFSetField(tif, TIFFTAG_ICCPROFILE, static_cast<uint32_t>(v.iccProfile.size()), v.iccProfile.data());
    }

    if (TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE);
        TIFFSetField(tif, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
        TIFFSetField(tif, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
    }

    const uint32_t rowsPerStrip = TIFFDefaultStripSize(tif, static_cast<uint32_t>(h));
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip > 0 ? rowsPerStrip : static_cast<uint32_t>(h));

    // TIFFWriteScanline may modify the input buffer in-place when using predictors, so copy into a scratch row.
    std::vector<uint8_t> rowScratch(rowBytes);
    const uint8_t* base = static_cast<const uint8_t*>(outimage.data);
    bool writeOk = true;
    for (int y = 0; y < h; ++y)
    {
        std::memcpy(rowScratch.data(), base + static_cast<size_t>(y) * rowBytes, rowBytes);
        if (TIFFWriteScanline(tif, rowScratch.data(), static_cast<uint32_t>(y), 0) < 0)
        {
            writeOk = false;
            break;
        }
    }

    if (writeOk && TIFFFlush(tif) != 1)
        writeOk = false;
    TIFFClose(tif);

    if (!writeOk || ctx.failed || ctx.buf.empty() || ctx.buf.size() > static_cast<size_t>(INT_MAX))
    {
        v.err = tiffErr.empty() ? "failed to encode tiff image" : tiffErr;
        v.err_code = ctx.failed ? "oom" : "io_error";
        return false;
    }

    void* outBuf = malloc(ctx.buf.size());
    if (!outBuf)
    {
        v.err = "failed to allocate tiff output buffer";
        v.err_code = "oom";
        return false;
    }
    std::memcpy(outBuf, ctx.buf.data(), ctx.buf.size());
    v.out = outBuf;
    v.outSize = static_cast<int>(ctx.buf.size());
    return true;
}

#endif // TIFF_IMAGE_H
