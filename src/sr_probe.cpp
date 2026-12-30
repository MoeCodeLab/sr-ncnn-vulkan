#include "sr_probe.h"
#include "sr_internal.h"
#include "common_image.h"
#ifdef SR_ENABLE_CODEC_AVIF
#include "avif_image.h"
#endif
#include "heif_image.h"
#ifdef SR_ENABLE_CODEC_TIFF
#include "tiff_image.h"
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
#include "jp2_image.h"
#endif
#include "ico_image.h"
#include "pnm_psd_tga_image.h"

#ifdef SR_ENABLE_CODEC_JXL
#ifndef JXL_STATIC_DEFINE
#define JXL_STATIC_DEFINE
#endif
#include <jxl/decode.h>
#endif
#include <jpeglib.h>
#include "webp/demux.h"
#include "spng.h"

#include <setjmp.h>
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

namespace {

struct ProbeJpegErrMgr
{
    struct jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

static void probe_jpeg_error_exit(j_common_ptr cinfo)
{
    ProbeJpegErrMgr* err = reinterpret_cast<ProbeJpegErrMgr*>(cinfo->err);
    longjmp(err->setjmp_buffer, 1);
}

static void probe_jpeg_silent_msg(j_common_ptr cinfo, int msg_level)
{
    (void)cinfo;
    (void)msg_level;
}

static void probe_jpeg_silent_out(j_common_ptr cinfo)
{
    (void)cinfo;
}

struct ProbeJpegInfo
{
    int width;
    int height;
    int bitDepth;
    int orientation;
};

// Pure-C noinline helper so setjmp/longjmp never crosses C++ destructors.
SR_NOINLINE static bool probe_jpeg_core(const unsigned char* data, unsigned long size, ProbeJpegInfo* out)
{
    struct jpeg_decompress_struct cinfo;
    ProbeJpegErrMgr jerr;
    std::memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr.pub);
    cinfo.err->error_exit = probe_jpeg_error_exit;
    cinfo.err->emit_message = probe_jpeg_silent_msg;
    cinfo.err->output_message = probe_jpeg_silent_out;

    if (setjmp(jerr.setjmp_buffer))
    {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
    jpeg_mem_src(&cinfo, data, size);

    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK)
    {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    if (cinfo.image_width == 0 || cinfo.image_height == 0 ||
        cinfo.image_width > static_cast<JDIMENSION>(INT_MAX) ||
        cinfo.image_height > static_cast<JDIMENSION>(INT_MAX))
    {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    int orientation = 1;
    for (jpeg_saved_marker_ptr m = cinfo.marker_list; m != NULL; m = m->next)
    {
        if (m->marker == JPEG_APP0 + 1)
        {
            orientation = get_exif_orientation(m->data, m->data_length);
            if (orientation != 1)
                break;
        }
    }

    out->width = static_cast<int>(cinfo.image_width);
    out->height = static_cast<int>(cinfo.image_height);
    out->bitDepth = (cinfo.data_precision > 8) ? static_cast<int>(cinfo.data_precision) : 8;
    out->orientation = orientation;

    jpeg_destroy_decompress(&cinfo);
    return true;
}

static bool probe_webp(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    if (size < 12 || std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WEBP", 4) != 0)
        return false;
    matched_sig = true;

    const WebPData webp_data = { data, size };
    WebPDemuxer* demux = WebPDemux(&webp_data);
    if (!demux)
    {
        out.err = "failed to parse webp header";
        out.errorCode = "io_error";
        return false;
    }

    uint32_t flags = WebPDemuxGetI(demux, WEBP_FF_FORMAT_FLAGS);
    uint32_t w = WebPDemuxGetI(demux, WEBP_FF_CANVAS_WIDTH);
    uint32_t h = WebPDemuxGetI(demux, WEBP_FF_CANVAS_HEIGHT);
    uint32_t frame_count = WebPDemuxGetI(demux, WEBP_FF_FRAME_COUNT);
    uint32_t loop_count = WebPDemuxGetI(demux, WEBP_FF_LOOP_COUNT);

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
    WebPDemuxDelete(demux);

    if (w == 0 || h == 0 || w > static_cast<uint32_t>(INT_MAX) || h > static_cast<uint32_t>(INT_MAX))
    {
        out.err = "invalid webp dimensions";
        out.errorCode = "io_error";
        return false;
    }

    bool is_anim = ((flags & ANIMATION_FLAG) != 0) && (frame_count > 1);
    out.format = "webp";
    out.origWidth = static_cast<int>(w);
    out.origHeight = static_cast<int>(h);
    out.isAnimated = is_anim;
    out.frameCount = is_anim ? sr_clamp_u32_to_int(frame_count) : 1;
    out.hasAlpha = (flags & ALPHA_FLAG) != 0;
    out.bitDepth = 8;
    out.loopCount = is_anim ? sr_clamp_u32_to_int(loop_count) : 1;
    out.orientation = orientation;
    return true;
}

static bool probe_png_or_apng(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (size < 8 || std::memcmp(data, sig, 8) != 0)
        return false;
    matched_sig = true;

    spng_ctx* ctx = spng_ctx_new(0);
    if (!ctx)
    {
        out.err = "failed to create spng context";
        out.errorCode = "oom";
        return false;
    }

    int ret = spng_set_png_buffer(ctx, data, size);
    if (ret != 0)
    {
        out.err = spng_strerror(ret);
        out.errorCode = "io_error";
        spng_ctx_free(ctx);
        return false;
    }

    struct spng_ihdr ihdr;
    ret = spng_get_ihdr(ctx, &ihdr);
    if (ret != 0 || ihdr.width == 0 || ihdr.height == 0 ||
        ihdr.width > static_cast<uint32_t>(INT_MAX) ||
        ihdr.height > static_cast<uint32_t>(INT_MAX))
    {
        out.err = (ret != 0) ? spng_strerror(ret) : "invalid png dimensions";
        out.errorCode = "io_error";
        spng_ctx_free(ctx);
        return false;
    }

    bool has_alpha = (ihdr.color_type == SPNG_COLOR_TYPE_TRUECOLOR_ALPHA ||
                      ihdr.color_type == SPNG_COLOR_TYPE_GRAYSCALE_ALPHA);
    if (!has_alpha)
    {
        struct spng_trns trns;
        if (spng_get_trns(ctx, &trns) == 0)
            has_alpha = true;
    }
    spng_ctx_free(ctx);

    uint32_t num_frames = 1;
    uint32_t num_plays = 0;
    bool first_hidden = false;
    bool has_actl = sr_png_scan_actl(data, size, num_frames, num_plays, first_hidden);
    bool is_apng = has_actl && (num_frames > 1);

    out.format = is_apng ? "apng" : "png";
    out.origWidth = static_cast<int>(ihdr.width);
    out.origHeight = static_cast<int>(ihdr.height);
    out.isAnimated = is_apng;
    out.frameCount = is_apng ? static_cast<int>(num_frames) : 1;
    out.hasAlpha = has_alpha;
    out.bitDepth = (ihdr.bit_depth == 16) ? 16 : 8;
    out.loopCount = is_apng ? static_cast<int>(num_plays) : 1;
    out.orientation = sr_png_find_exif_orientation(data, size);
    return true;
}

static bool probe_jpeg(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    if (size < 2 || data[0] != 0xFF || data[1] != 0xD8)
        return false;
    matched_sig = true;

    ProbeJpegInfo info = { 0, 0, 8, 1 };
    if (!probe_jpeg_core(data, static_cast<unsigned long>(size), &info))
    {
        out.err = "failed to parse jpeg header";
        out.errorCode = "io_error";
        return false;
    }

    out.format = "jpg";
    out.origWidth = info.width;
    out.origHeight = info.height;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = false;
    out.bitDepth = info.bitDepth;
    out.loopCount = 1;
    out.orientation = info.orientation;
    return true;
}

#ifdef SR_ENABLE_CODEC_JXL
static bool probe_jxl(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    JxlSignature sig = JxlSignatureCheck(data, size);
    if (sig != JXL_SIG_CODESTREAM && sig != JXL_SIG_CONTAINER)
        return false;
    matched_sig = true;

    JxlDecoder* dec = JxlDecoderCreate(NULL);
    if (!dec)
    {
        out.err = "failed to create jxl decoder";
        out.errorCode = "oom";
        return false;
    }

    // Must keep orientation so info.orientation and origWidth/origHeight reflect raw stored dimensions.
    if (JxlDecoderSetKeepOrientation(dec, JXL_TRUE) != JXL_DEC_SUCCESS ||
        JxlDecoderSubscribeEvents(dec, JXL_DEC_BASIC_INFO | JXL_DEC_FRAME) != JXL_DEC_SUCCESS ||
        JxlDecoderSetInput(dec, data, size) != JXL_DEC_SUCCESS)
    {
        JxlDecoderDestroy(dec);
        out.err = "failed to initialize jxl probe";
        out.errorCode = "io_error";
        return false;
    }
    JxlDecoderCloseInput(dec);

    JxlBasicInfo info;
    std::memset(&info, 0, sizeof(info));
    bool got_basic_info = false;
    bool is_anim = false;

    for (;;)
    {
        JxlDecoderStatus status = JxlDecoderProcessInput(dec);
        if (status == JXL_DEC_BASIC_INFO)
        {
            if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS ||
                info.xsize == 0 || info.ysize == 0 ||
                info.xsize > static_cast<uint32_t>(INT_MAX) ||
                info.ysize > static_cast<uint32_t>(INT_MAX))
            {
                JxlDecoderDestroy(dec);
                out.err = "failed to parse jxl basic info";
                out.errorCode = "io_error";
                return false;
            }
            got_basic_info = true;
            if (info.have_animation != JXL_TRUE)
            {
                is_anim = false;
                break;
            }
            // Continue without allocating output buffer to inspect frame 0 is_last flag
            is_anim = true;
        }
        else if (status == JXL_DEC_FRAME)
        {
            JxlFrameHeader fh;
            if (JxlDecoderGetFrameHeader(dec, &fh) == JXL_DEC_SUCCESS)
            {
                if (fh.is_last == JXL_TRUE)
                    is_anim = false;
            }
            break;
        }
        else if (status == JXL_DEC_SUCCESS || status == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
        {
            break;
        }
        else
        {
            // Error or truncated before basic info
            if (!got_basic_info)
            {
                JxlDecoderDestroy(dec);
                out.err = "failed to parse jxl header";
                out.errorCode = "io_error";
                return false;
            }
            break;
        }
    }

    JxlDecoderDestroy(dec);
    if (!got_basic_info)
    {
        out.err = "incomplete jxl header";
        out.errorCode = "io_error";
        return false;
    }

    out.format = "jxl";
    out.origWidth = static_cast<int>(info.xsize);
    out.origHeight = static_cast<int>(info.ysize);
    out.isAnimated = is_anim;
    out.frameCount = is_anim ? 0 : 1;
    out.hasAlpha = (info.alpha_bits > 0);
    out.bitDepth = (info.bits_per_sample > 0) ? static_cast<int>(info.bits_per_sample) : 8;
    out.loopCount = is_anim ? sr_clamp_u32_to_int(info.animation.num_loops) : 1;
    out.orientation = (info.orientation >= 1 && info.orientation <= 8) ? static_cast<int>(info.orientation) : 1;
    return true;
}
#endif // SR_ENABLE_CODEC_JXL

static bool probe_gif(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    if (size < 6 || (std::memcmp(data, "GIF87a", 6) != 0 && std::memcmp(data, "GIF89a", 6) != 0))
        return false;
    matched_sig = true;

    int w = 0, h = 0, frames = 0, loop_count = 1;
    bool has_alpha = false;
    bool has_dispose_prev = false;
    if (!sr_gif_scan_info(data, size, w, h, frames, loop_count, has_alpha, &has_dispose_prev))
    {
        out.err = "failed to parse gif header";
        out.errorCode = "io_error";
        return false;
    }

    out.format = "gif";
    out.origWidth = w;
    out.origHeight = h;
    out.isAnimated = (frames > 1);
    out.frameCount = frames;
    out.hasAlpha = has_alpha;
    out.bitDepth = 8;
    out.loopCount = loop_count;
    out.orientation = 1;
    out.hasDisposePrev = has_dispose_prev;
    return true;
}

static bool probe_bmp(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    if (size < 2 || data[0] != 'B' || data[1] != 'M')
        return false;
    matched_sig = true;

    if (size < 26)
    {
        out.err = "truncated bmp header";
        out.errorCode = "io_error";
        return false;
    }

    uint32_t dib_size = static_cast<uint32_t>(data[14]) |
                        (static_cast<uint32_t>(data[15]) << 8) |
                        (static_cast<uint32_t>(data[16]) << 16) |
                        (static_cast<uint32_t>(data[17]) << 24);
    int w = 0;
    int h = 0;
    int bpp = 0;
    bool has_alpha = false;

    if (dib_size == 12)
    {
        w = static_cast<int>(sr_read_le16(data + 18));
        h = static_cast<int>(sr_read_le16(data + 20));
        bpp = static_cast<int>(sr_read_le16(data + 24));
    }
    else if (dib_size >= 40 && size >= 30)
    {
        int32_t raw_w = static_cast<int32_t>(
            static_cast<uint32_t>(data[18]) |
            (static_cast<uint32_t>(data[19]) << 8) |
            (static_cast<uint32_t>(data[20]) << 16) |
            (static_cast<uint32_t>(data[21]) << 24));
        int32_t raw_h = static_cast<int32_t>(
            static_cast<uint32_t>(data[22]) |
            (static_cast<uint32_t>(data[23]) << 8) |
            (static_cast<uint32_t>(data[24]) << 16) |
            (static_cast<uint32_t>(data[25]) << 24));
        if (raw_w <= 0 || raw_h == 0 || raw_h == INT32_MIN)
        {
            out.err = "invalid bmp dimensions";
            out.errorCode = "io_error";
            return false;
        }
        w = raw_w;
        h = (raw_h < 0) ? -raw_h : raw_h;
        bpp = static_cast<int>(sr_read_le16(data + 28));
        if (bpp == 32)
        {
            uint32_t compress = 0;
            if (size >= 34)
            {
                compress = static_cast<uint32_t>(data[30]) |
                           (static_cast<uint32_t>(data[31]) << 8) |
                           (static_cast<uint32_t>(data[32]) << 16) |
                           (static_cast<uint32_t>(data[33]) << 24);
            }
            if (dib_size >= 56 && size >= 70)
            {
                uint32_t alpha_mask = static_cast<uint32_t>(data[66]) |
                                      (static_cast<uint32_t>(data[67]) << 8) |
                                      (static_cast<uint32_t>(data[68]) << 16) |
                                      (static_cast<uint32_t>(data[69]) << 24);
                has_alpha = (alpha_mask != 0);
            }
            else if (dib_size == 40 && compress == 3)
            {
                has_alpha = false;
            }
            else
            {
                has_alpha = true;
            }
        }
    }
    else
    {
        out.err = "unsupported bmp header";
        out.errorCode = "io_error";
        return false;
    }

    if (w <= 0 || h <= 0)
    {
        out.err = "invalid bmp dimensions";
        out.errorCode = "io_error";
        return false;
    }

    out.format = "bmp";
    out.origWidth = w;
    out.origHeight = h;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = has_alpha;
    out.bitDepth = 8;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

} // namespace

int sr_probe(const unsigned char* data, unsigned int size, int autoTransformOverride, SrProbeResult& result)
{
    result = SrProbeResult();
    if (!data || size == 0)
    {
        result.err = "invalid data";
        result.errorCode = "invalid_arg";
        result.isSuc = false;
        return 1;
    }

    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    const size_t len = static_cast<size_t>(size);
    bool matched_sig = false;

    const bool auto_transform = (autoTransformOverride < 0)
        ? sr_get_global_auto_transform()
        : (autoTransformOverride != 0);

    bool ok = probe_webp(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_png_or_apng(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_jpeg(bytes, len, result, matched_sig);
#ifdef SR_ENABLE_CODEC_JXL
    if (!ok && !matched_sig)
        ok = probe_jxl(bytes, len, result, matched_sig);
#endif
#ifdef SR_ENABLE_CODEC_AVIF
    if (!ok && !matched_sig)
        ok = probe_avif(bytes, len, result, matched_sig);
#endif
    if (!ok && !matched_sig)
        ok = probe_heif(bytes, len, result, matched_sig, auto_transform);
#ifdef SR_ENABLE_CODEC_TIFF
    if (!ok && !matched_sig)
        ok = probe_tiff(bytes, len, result, matched_sig);
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
    if (!ok && !matched_sig)
        ok = probe_jp2(bytes, len, result, matched_sig);
#endif
    if (!ok && !matched_sig)
        ok = probe_gif(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_bmp(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_ico(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_psd(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_pnm(bytes, len, result, matched_sig);
    if (!ok && !matched_sig)
        ok = probe_tga(bytes, len, result, matched_sig);

    if (!ok)
    {
        if (result.errorCode.empty() || result.errorCode == "ok")
        {
            result.errorCode = matched_sig ? "io_error" : "unsupported";
        }
        if (result.err.empty())
        {
            result.err = matched_sig ? "failed to parse image header" : "unsupported image format";
        }
        result.isSuc = false;
        return 1;
    }

    const bool swap_wh = auto_transform && (result.orientation >= 5 && result.orientation <= 8);
    result.width = swap_wh ? result.origHeight : result.origWidth;
    result.height = swap_wh ? result.origWidth : result.origHeight;
    result.err.clear();
    result.errorCode = "ok";
    result.isSuc = true;
    return 1;
}
