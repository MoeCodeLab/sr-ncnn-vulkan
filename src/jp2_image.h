#ifndef JP2_IMAGE_H
#define JP2_IMAGE_H

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef OPJ_STATIC
#define OPJ_STATIC
#endif
#include <openjpeg.h>

#include "sr_main.h"
#include "sr_probe.h"
#include "common_image.h"

static inline bool sr_detect_jp2_codec(const uint8_t* data, size_t size, OPJ_CODEC_FORMAT& codecFmt)
{
    if (!data || size < 4)
        return false;
    static const uint8_t kJp2Sig[12] = {
        0x00, 0x00, 0x00, 0x0C, 0x6A, 0x50, 0x20, 0x20, 0x0D, 0x0A, 0x87, 0x0A
    };
    if (size >= 12 && std::memcmp(data, kJp2Sig, 12) == 0)
    {
        codecFmt = OPJ_CODEC_JP2;
        return true;
    }
    if (data[0] == 0xFF && data[1] == 0x4F && data[2] == 0xFF && data[3] == 0x51)
    {
        codecFmt = OPJ_CODEC_J2K;
        return true;
    }
    return false;
}

struct SrJp2ReadCtx
{
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
};

struct SrJp2WriteCtx
{
    std::vector<uint8_t> buf;
    size_t pos = 0;
    bool failed = false;
};

static OPJ_SIZE_T sr_jp2_read_fn(void* dst, OPJ_SIZE_T nb_bytes, void* user_data)
{
    SrJp2ReadCtx* ctx = static_cast<SrJp2ReadCtx*>(user_data);
    if (!ctx || !dst || nb_bytes == 0 || ctx->pos >= ctx->size)
        return static_cast<OPJ_SIZE_T>(-1);
    size_t avail = ctx->size - ctx->pos;
    size_t n = std::min(avail, static_cast<size_t>(nb_bytes));
    std::memcpy(dst, ctx->data + ctx->pos, n);
    ctx->pos += n;
    return static_cast<OPJ_SIZE_T>(n);
}

static OPJ_OFF_T sr_jp2_read_skip_fn(OPJ_OFF_T nb_bytes, void* user_data)
{
    SrJp2ReadCtx* ctx = static_cast<SrJp2ReadCtx*>(user_data);
    if (!ctx)
        return -1;
    int64_t next = static_cast<int64_t>(ctx->pos) + static_cast<int64_t>(nb_bytes);
    if (next < 0)
        return -1;
    if (static_cast<size_t>(next) > ctx->size)
    {
        OPJ_OFF_T skipped = static_cast<OPJ_OFF_T>(ctx->size - ctx->pos);
        ctx->pos = ctx->size;
        return skipped;
    }
    ctx->pos = static_cast<size_t>(next);
    return nb_bytes;
}

static OPJ_BOOL sr_jp2_read_seek_fn(OPJ_OFF_T nb_bytes, void* user_data)
{
    SrJp2ReadCtx* ctx = static_cast<SrJp2ReadCtx*>(user_data);
    if (!ctx || nb_bytes < 0 || static_cast<size_t>(nb_bytes) > ctx->size)
        return OPJ_FALSE;
    ctx->pos = static_cast<size_t>(nb_bytes);
    return OPJ_TRUE;
}

static OPJ_SIZE_T sr_jp2_write_fn(void* src, OPJ_SIZE_T nb_bytes, void* user_data)
{
    SrJp2WriteCtx* ctx = static_cast<SrJp2WriteCtx*>(user_data);
    if (!ctx || !src || ctx->failed)
        return static_cast<OPJ_SIZE_T>(-1);
    const size_t n = static_cast<size_t>(nb_bytes);
    if (n > static_cast<size_t>(INT_MAX) || ctx->pos > static_cast<size_t>(INT_MAX) - n)
    {
        ctx->failed = true;
        return static_cast<OPJ_SIZE_T>(-1);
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
            return static_cast<OPJ_SIZE_T>(-1);
        }
    }
    std::memcpy(ctx->buf.data() + ctx->pos, src, n);
    ctx->pos = endPos;
    return nb_bytes;
}

static OPJ_OFF_T sr_jp2_write_skip_fn(OPJ_OFF_T nb_bytes, void* user_data)
{
    SrJp2WriteCtx* ctx = static_cast<SrJp2WriteCtx*>(user_data);
    if (!ctx || ctx->failed)
        return -1;
    int64_t next = static_cast<int64_t>(ctx->pos) + static_cast<int64_t>(nb_bytes);
    if (next < 0 || next > static_cast<int64_t>(INT_MAX))
        return -1;
    ctx->pos = static_cast<size_t>(next);
    if (ctx->pos > ctx->buf.size())
    {
        try
        {
            ctx->buf.resize(ctx->pos, 0);
        }
        catch (...)
        {
            ctx->failed = true;
            return -1;
        }
    }
    return nb_bytes;
}

static OPJ_BOOL sr_jp2_write_seek_fn(OPJ_OFF_T nb_bytes, void* user_data)
{
    SrJp2WriteCtx* ctx = static_cast<SrJp2WriteCtx*>(user_data);
    if (!ctx || ctx->failed || nb_bytes < 0 || nb_bytes > static_cast<OPJ_OFF_T>(INT_MAX))
        return OPJ_FALSE;
    ctx->pos = static_cast<size_t>(nb_bytes);
    if (ctx->pos > ctx->buf.size())
    {
        try
        {
            ctx->buf.resize(ctx->pos, 0);
        }
        catch (...)
        {
            ctx->failed = true;
            return OPJ_FALSE;
        }
    }
    return OPJ_TRUE;
}

static void sr_jp2_error_cb(const char* msg, void* client_data)
{
    if (client_data && msg)
    {
        std::string* errStr = static_cast<std::string*>(client_data);
        if (errStr->empty())
        {
            *errStr = msg;
            while (!errStr->empty() && (errStr->back() == '\n' || errStr->back() == '\r'))
                errStr->pop_back();
        }
    }
}

static void sr_jp2_silent_cb(const char*, void*)
{
}

static inline opj_stream_t* sr_jp2_create_read_stream(SrJp2ReadCtx& ctx)
{
    opj_stream_t* stream = opj_stream_default_create(OPJ_TRUE);
    if (!stream)
        return nullptr;
    opj_stream_set_read_function(stream, sr_jp2_read_fn);
    opj_stream_set_skip_function(stream, sr_jp2_read_skip_fn);
    opj_stream_set_seek_function(stream, sr_jp2_read_seek_fn);
    opj_stream_set_user_data(stream, &ctx, nullptr);
    opj_stream_set_user_data_length(stream, static_cast<OPJ_UINT64>(ctx.size));
    return stream;
}

static inline opj_stream_t* sr_jp2_create_write_stream(SrJp2WriteCtx& ctx)
{
    opj_stream_t* stream = opj_stream_default_create(OPJ_FALSE);
    if (!stream)
        return nullptr;
    opj_stream_set_write_function(stream, sr_jp2_write_fn);
    opj_stream_set_skip_function(stream, sr_jp2_write_skip_fn);
    opj_stream_set_seek_function(stream, sr_jp2_write_seek_fn);
    opj_stream_set_user_data(stream, &ctx, nullptr);
    return stream;
}

static inline bool probe_jp2(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    OPJ_CODEC_FORMAT codecFmt = OPJ_CODEC_JP2;
    if (!sr_detect_jp2_codec(data, size, codecFmt))
        return false;
    matched_sig = true;

    opj_codec_t* codec = opj_create_decompress(codecFmt);
    if (!codec)
    {
        out.err = "failed to create openjpeg decoder";
        out.errorCode = "oom";
        return false;
    }

    std::string jp2Err;
    opj_set_info_handler(codec, sr_jp2_silent_cb, nullptr);
    opj_set_warning_handler(codec, sr_jp2_silent_cb, nullptr);
    opj_set_error_handler(codec, sr_jp2_error_cb, &jp2Err);

    opj_dparameters_t params;
    opj_set_default_decoder_parameters(&params);
    if (!opj_setup_decoder(codec, &params))
    {
        opj_destroy_codec(codec);
        out.err = jp2Err.empty() ? "failed to setup openjpeg decoder" : jp2Err;
        out.errorCode = "io_error";
        return false;
    }

    SrJp2ReadCtx ctx;
    ctx.data = data;
    ctx.size = size;
    ctx.pos = 0;
    opj_stream_t* stream = sr_jp2_create_read_stream(ctx);
    if (!stream)
    {
        opj_destroy_codec(codec);
        out.err = "failed to create openjpeg stream";
        out.errorCode = "oom";
        return false;
    }

    opj_image_t* image = nullptr;
    if (!opj_read_header(stream, codec, &image) || !image)
    {
        if (image) opj_image_destroy(image);
        opj_stream_destroy(stream);
        opj_destroy_codec(codec);
        out.err = jp2Err.empty() ? "failed to read jpeg2000 header" : jp2Err;
        out.errorCode = "io_error";
        return false;
    }

    const uint64_t w = (image->x1 > image->x0) ? static_cast<uint64_t>(image->x1 - image->x0) : 0ULL;
    const uint64_t h = (image->y1 > image->y0) ? static_cast<uint64_t>(image->y1 - image->y0) : 0ULL;
    const uint32_t numcomps = image->numcomps;
    uint32_t maxPrec = 8;
    bool hasAlpha = (numcomps == 2 || numcomps >= 4);
    for (uint32_t i = 0; i < numcomps; ++i)
    {
        if (image->comps[i].prec > maxPrec)
            maxPrec = image->comps[i].prec;
        if (image->comps[i].alpha != 0)
            hasAlpha = true;
    }

    opj_image_destroy(image);
    opj_stream_destroy(stream);
    opj_destroy_codec(codec);

    if (w == 0 || h == 0 || w > static_cast<uint64_t>(INT_MAX) || h > static_cast<uint64_t>(INT_MAX) || numcomps == 0)
    {
        out.err = "invalid jpeg2000 dimensions";
        out.errorCode = "io_error";
        return false;
    }

    out.format = (codecFmt == OPJ_CODEC_J2K) ? "j2k" : "jp2";
    out.origWidth = static_cast<int>(w);
    out.origHeight = static_cast<int>(h);
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = hasAlpha;
    out.bitDepth = (maxPrec > 8) ? static_cast<int>(std::min<uint32_t>(maxPrec, 16u)) : 8;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

static inline uint32_t sr_jp2_sample_to_u32(const opj_image_comp_t& comp, int32_t raw, uint32_t targetMax)
{
    const uint32_t prec = std::min<uint32_t>(std::max<uint32_t>(comp.prec, 1u), 16u);
    const int64_t maxSrc = (1LL << prec) - 1LL;
    int64_t val = static_cast<int64_t>(raw);
    if (comp.sgnd)
        val += (1LL << (prec - 1u));
    if (val < 0) val = 0;
    if (val > maxSrc) val = maxSrc;
    if (static_cast<uint64_t>(maxSrc) == static_cast<uint64_t>(targetMax))
        return static_cast<uint32_t>(val);
    return static_cast<uint32_t>((static_cast<uint64_t>(val) * static_cast<uint64_t>(targetMax) + static_cast<uint64_t>(maxSrc / 2)) / static_cast<uint64_t>(maxSrc));
}

static inline int32_t sr_jp2_fetch_comp(const opj_image_comp_t& comp, uint32_t x, uint32_t y)
{
    uint32_t dx = (comp.dx > 0) ? comp.dx : 1u;
    uint32_t dy = (comp.dy > 0) ? comp.dy : 1u;
    uint32_t cx = x / dx;
    uint32_t cy = y / dy;
    if (cx >= comp.w) cx = comp.w - 1u;
    if (cy >= comp.h) cy = comp.h - 1u;
    return comp.data[static_cast<size_t>(cy) * static_cast<size_t>(comp.w) + static_cast<size_t>(cx)];
}

static inline bool load_jp2(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* data = static_cast<const uint8_t*>(v.fileDate);
    const size_t size = static_cast<size_t>(v.fileSize);
    OPJ_CODEC_FORMAT codecFmt = OPJ_CODEC_JP2;
    if (!sr_detect_jp2_codec(data, size, codecFmt))
        return false;

    opj_codec_t* codec = opj_create_decompress(codecFmt);
    if (!codec)
    {
        v.err = "failed to create openjpeg decoder";
        v.err_code = "oom";
        return false;
    }

    std::string jp2Err;
    opj_set_info_handler(codec, sr_jp2_silent_cb, nullptr);
    opj_set_warning_handler(codec, sr_jp2_silent_cb, nullptr);
    opj_set_error_handler(codec, sr_jp2_error_cb, &jp2Err);

    opj_dparameters_t params;
    opj_set_default_decoder_parameters(&params);
    if (!opj_setup_decoder(codec, &params))
    {
        opj_destroy_codec(codec);
        v.err = jp2Err.empty() ? "failed to setup openjpeg decoder" : jp2Err;
        v.err_code = "io_error";
        return false;
    }

    SrJp2ReadCtx ctx;
    ctx.data = data;
    ctx.size = size;
    ctx.pos = 0;
    opj_stream_t* stream = sr_jp2_create_read_stream(ctx);
    if (!stream)
    {
        opj_destroy_codec(codec);
        v.err = "failed to create openjpeg stream";
        v.err_code = "oom";
        return false;
    }

    opj_image_t* image = nullptr;
    if (!opj_read_header(stream, codec, &image) || !image)
    {
        if (image) opj_image_destroy(image);
        opj_stream_destroy(stream);
        opj_destroy_codec(codec);
        v.err = jp2Err.empty() ? "failed to read jpeg2000 header" : jp2Err;
        v.err_code = "io_error";
        return false;
    }

    const uint64_t w64 = (image->x1 > image->x0) ? static_cast<uint64_t>(image->x1 - image->x0) : 0ULL;
    const uint64_t h64 = (image->y1 > image->y0) ? static_cast<uint64_t>(image->y1 - image->y0) : 0ULL;
    if (w64 == 0 || h64 == 0 || image->numcomps == 0 ||
        !sr_check_decode_dims(w64, h64, v.err, v.err_code))
    {
        opj_image_destroy(image);
        opj_stream_destroy(stream);
        opj_destroy_codec(codec);
        if (v.err.empty())
        {
            v.err = "invalid jpeg2000 dimensions";
            v.err_code = "io_error";
        }
        return false;
    }

    if (!opj_decode(codec, stream, image) || !opj_end_decompress(codec, stream))
    {
        opj_image_destroy(image);
        opj_stream_destroy(stream);
        opj_destroy_codec(codec);
        v.err = jp2Err.empty() ? "failed to decode jpeg2000 image" : jp2Err;
        v.err_code = "io_error";
        return false;
    }

    opj_stream_destroy(stream);
    opj_destroy_codec(codec);

    const uint32_t w = static_cast<uint32_t>(w64);
    const uint32_t h = static_cast<uint32_t>(h64);
    const uint32_t numcomps = image->numcomps;

    for (uint32_t i = 0; i < std::min<uint32_t>(numcomps, 4u); ++i)
    {
        if (!image->comps[i].data || image->comps[i].w == 0 || image->comps[i].h == 0)
        {
            opj_image_destroy(image);
            v.err = "missing decoded jpeg2000 component data";
            v.err_code = "io_error";
            return false;
        }
    }

    uint32_t maxPrec = 8;
    for (uint32_t i = 0; i < std::min<uint32_t>(numcomps, 4u); ++i)
    {
        if (image->comps[i].prec > maxPrec)
            maxPrec = image->comps[i].prec;
    }
    const bool highBitDepth = (maxPrec > 8);
    const bool hasAlpha = (numcomps == 2 || numcomps >= 4);
    const int outCh = hasAlpha ? 4 : 3;
    const uint32_t targetMax = highBitDepth ? 65535u : 255u;
    const size_t bytesPerSample = highBitDepth ? 2u : 1u;
    const bool isSycc = (image->color_space == OPJ_CLRSPC_SYCC || image->color_space == OPJ_CLRSPC_EYCC) && numcomps >= 3;

    // Extract ICC profile if present
    if (image->icc_profile_buf && image->icc_profile_len > 0 && image->icc_profile_len <= 16u * 1024u * 1024u)
    {
        if (sr_is_valid_rgb_icc(image->icc_profile_buf, static_cast<size_t>(image->icc_profile_len)))
            v.iccProfile.assign(image->icc_profile_buf, image->icc_profile_buf + image->icc_profile_len);
    }

    ncnn::Mat* mat = new ncnn::Mat();
    mat->create(static_cast<int>(w), static_cast<int>(h), static_cast<size_t>(outCh) * bytesPerSample, outCh);
    if (mat->empty())
    {
        delete mat;
        opj_image_destroy(image);
        v.err = "failed to allocate jpeg2000 output buffer";
        v.err_code = "oom";
        return false;
    }

    const double halfScale = static_cast<double>(targetMax) * 0.5;
    for (uint32_t y = 0; y < h; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
        {
            uint32_t r = 0, g = 0, b = 0, a = targetMax;
            if (numcomps == 1)
            {
                r = g = b = sr_jp2_sample_to_u32(image->comps[0], sr_jp2_fetch_comp(image->comps[0], x, y), targetMax);
            }
            else if (numcomps == 2)
            {
                r = g = b = sr_jp2_sample_to_u32(image->comps[0], sr_jp2_fetch_comp(image->comps[0], x, y), targetMax);
                a = sr_jp2_sample_to_u32(image->comps[1], sr_jp2_fetch_comp(image->comps[1], x, y), targetMax);
            }
            else if (isSycc)
            {
                double Y = static_cast<double>(sr_jp2_sample_to_u32(image->comps[0], sr_jp2_fetch_comp(image->comps[0], x, y), targetMax));
                double Cb = static_cast<double>(sr_jp2_sample_to_u32(image->comps[1], sr_jp2_fetch_comp(image->comps[1], x, y), targetMax)) - halfScale;
                double Cr = static_cast<double>(sr_jp2_sample_to_u32(image->comps[2], sr_jp2_fetch_comp(image->comps[2], x, y), targetMax)) - halfScale;
                double rf = std::round(Y + 1.402 * Cr);
                double gf = std::round(Y - 0.344136 * Cb - 0.714136 * Cr);
                double bf = std::round(Y + 1.772 * Cb);
                r = static_cast<uint32_t>(std::min<double>(static_cast<double>(targetMax), std::max<double>(0.0, rf)));
                g = static_cast<uint32_t>(std::min<double>(static_cast<double>(targetMax), std::max<double>(0.0, gf)));
                b = static_cast<uint32_t>(std::min<double>(static_cast<double>(targetMax), std::max<double>(0.0, bf)));
                if (numcomps >= 4)
                    a = sr_jp2_sample_to_u32(image->comps[3], sr_jp2_fetch_comp(image->comps[3], x, y), targetMax);
            }
            else
            {
                r = sr_jp2_sample_to_u32(image->comps[0], sr_jp2_fetch_comp(image->comps[0], x, y), targetMax);
                g = sr_jp2_sample_to_u32(image->comps[1], sr_jp2_fetch_comp(image->comps[1], x, y), targetMax);
                b = sr_jp2_sample_to_u32(image->comps[2], sr_jp2_fetch_comp(image->comps[2], x, y), targetMax);
                if (numcomps >= 4)
                    a = sr_jp2_sample_to_u32(image->comps[3], sr_jp2_fetch_comp(image->comps[3], x, y), targetMax);
            }

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * static_cast<size_t>(outCh);
            if (highBitDepth)
            {
                uint16_t* dst16 = static_cast<uint16_t*>(mat->data);
                dst16[idx + 0] = static_cast<uint16_t>(r);
                dst16[idx + 1] = static_cast<uint16_t>(g);
                dst16[idx + 2] = static_cast<uint16_t>(b);
                if (outCh == 4)
                    dst16[idx + 3] = static_cast<uint16_t>(a);
            }
            else
            {
                uint8_t* dst8 = static_cast<uint8_t*>(mat->data);
                dst8[idx + 0] = static_cast<uint8_t>(r);
                dst8[idx + 1] = static_cast<uint8_t>(g);
                dst8[idx + 2] = static_cast<uint8_t>(b);
                if (outCh == 4)
                    dst8[idx + 3] = static_cast<uint8_t>(a);
            }
        }
    }

    opj_image_destroy(image);

    v.inImage.push_back(mat);
    v.inFrame.push_back(100);
    v.bitDepth = highBitDepth ? 16 : 8;
    v.inBitDepth = highBitDepth ? static_cast<int>(std::min<uint32_t>(maxPrec, 16u)) : 8;
    v.isAnimated = false;
    v.loop_count = 1;
    v.load_format = (codecFmt == OPJ_CODEC_J2K) ? "j2k" : "jp2";
    if (v.save_format.empty())
        v.save_format = v.load_format;
    return true;
}

static inline bool jp2_save(Task& v, bool rawCodestream = false)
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
    const OPJ_UINT32 prec = is16 ? 16u : 8u;

    opj_image_cmptparm_t cmptparms[4];
    std::memset(cmptparms, 0, sizeof(cmptparms));
    for (int i = 0; i < ch; ++i)
    {
        cmptparms[i].dx = 1;
        cmptparms[i].dy = 1;
        cmptparms[i].w = static_cast<OPJ_UINT32>(w);
        cmptparms[i].h = static_cast<OPJ_UINT32>(h);
        cmptparms[i].x0 = 0;
        cmptparms[i].y0 = 0;
        cmptparms[i].prec = prec;
        cmptparms[i].sgnd = 0;
    }

    opj_image_t* image = opj_image_create(static_cast<OPJ_UINT32>(ch), cmptparms, OPJ_CLRSPC_SRGB);
    if (!image)
    {
        v.err = "failed to allocate openjpeg image";
        v.err_code = "oom";
        return false;
    }

    image->x0 = 0;
    image->y0 = 0;
    image->x1 = static_cast<OPJ_UINT32>(w);
    image->y1 = static_cast<OPJ_UINT32>(h);
    if (ch == 4)
        image->comps[3].alpha = 1;

    struct OpjImageOwner
    {
        opj_image_t* img;
        explicit OpjImageOwner(opj_image_t* p) : img(p) {}
        ~OpjImageOwner()
        {
            if (img)
            {
                img->icc_profile_buf = NULL;
                img->icc_profile_len = 0;
                opj_image_destroy(img);
                img = NULL;
            }
        }
        OpjImageOwner(const OpjImageOwner&) = delete;
        OpjImageOwner& operator=(const OpjImageOwner&) = delete;
    };

    struct OpjCodecOwner
    {
        opj_codec_t* ptr;
        explicit OpjCodecOwner(opj_codec_t* p) : ptr(p) {}
        ~OpjCodecOwner()
        {
            if (ptr)
            {
                opj_destroy_codec(ptr);
                ptr = NULL;
            }
        }
        OpjCodecOwner(const OpjCodecOwner&) = delete;
        OpjCodecOwner& operator=(const OpjCodecOwner&) = delete;
    };

    struct OpjStreamOwner
    {
        opj_stream_t* ptr;
        explicit OpjStreamOwner(opj_stream_t* p) : ptr(p) {}
        ~OpjStreamOwner()
        {
            if (ptr)
            {
                opj_stream_destroy(ptr);
                ptr = NULL;
            }
        }
        OpjStreamOwner(const OpjStreamOwner&) = delete;
        OpjStreamOwner& operator=(const OpjStreamOwner&) = delete;
    };

    SrJp2WriteCtx ctx;
    std::string jp2Err;
    bool ok = false;
    {
        OpjImageOwner imageOwner(image);

        // Embed RGB ICC profile into JP2 colr box (raw J2K codestream has no container box).
        if (!rawCodestream && !v.iccProfile.empty() && v.iccProfile.size() <= static_cast<size_t>(UINT32_MAX))
        {
            image->icc_profile_buf = const_cast<OPJ_BYTE*>(v.iccProfile.data());
            image->icc_profile_len = static_cast<OPJ_UINT32>(v.iccProfile.size());
        }

        const size_t numPixels = static_cast<size_t>(w) * static_cast<size_t>(h);
        if (is16)
        {
            const uint16_t* src16 = static_cast<const uint16_t*>(outimage.data);
            for (size_t i = 0; i < numPixels; ++i)
            {
                for (int c = 0; c < ch; ++c)
                    image->comps[c].data[i] = static_cast<OPJ_INT32>(src16[i * static_cast<size_t>(ch) + static_cast<size_t>(c)]);
            }
        }
        else
        {
            const uint8_t* src8 = static_cast<const uint8_t*>(outimage.data);
            for (size_t i = 0; i < numPixels; ++i)
            {
                for (int c = 0; c < ch; ++c)
                    image->comps[c].data[i] = static_cast<OPJ_INT32>(src8[i * static_cast<size_t>(ch) + static_cast<size_t>(c)]);
            }
        }

        opj_cparameters_t params;
        opj_set_default_encoder_parameters(&params);
        params.tcp_numlayers = 1;
        params.tcp_rates[0] = 0; // Lossless reversible 5-3 wavelet
        params.cp_disto_alloc = 1;
        params.irreversible = 0;
        // Ensure numresolution is valid for very small images (e.g. 1x1, 4x4)
        int minDim = std::min(w, h);
        int maxRes = 1;
        while (maxRes < 6 && (minDim >> maxRes) >= 1)
            ++maxRes;
        params.numresolution = maxRes;

        opj_codec_t* codec = opj_create_compress(rawCodestream ? OPJ_CODEC_J2K : OPJ_CODEC_JP2);
        if (!codec)
        {
            v.err = "failed to create openjpeg encoder";
            v.err_code = "oom";
            return false;
        }
        OpjCodecOwner codecOwner(codec);

        opj_set_info_handler(codec, sr_jp2_silent_cb, nullptr);
        opj_set_warning_handler(codec, sr_jp2_silent_cb, nullptr);
        opj_set_error_handler(codec, sr_jp2_error_cb, &jp2Err);

        if (!opj_setup_encoder(codec, &params, image))
        {
            v.err = jp2Err.empty() ? "failed to setup openjpeg encoder" : jp2Err;
            v.err_code = "io_error";
            return false;
        }

        opj_stream_t* stream = sr_jp2_create_write_stream(ctx);
        if (!stream)
        {
            v.err = "failed to create openjpeg write stream";
            v.err_code = "oom";
            return false;
        }
        OpjStreamOwner streamOwner(stream);

        ok = opj_start_compress(codec, image, stream) &&
             opj_encode(codec, stream) &&
             opj_end_compress(codec, stream);
    }

    if (!ok || ctx.failed || ctx.buf.empty() || ctx.buf.size() > static_cast<size_t>(INT_MAX))
    {
        v.err = jp2Err.empty() ? "failed to encode jpeg2000 image" : jp2Err;
        v.err_code = ctx.failed ? "oom" : "io_error";
        return false;
    }

    void* outBuf = malloc(ctx.buf.size());
    if (!outBuf)
    {
        v.err = "failed to allocate jpeg2000 output buffer";
        v.err_code = "oom";
        return false;
    }
    std::memcpy(outBuf, ctx.buf.data(), ctx.buf.size());
    v.out = outBuf;
    v.outSize = static_cast<int>(ctx.buf.size());
    return true;
}

#endif // JP2_IMAGE_H
