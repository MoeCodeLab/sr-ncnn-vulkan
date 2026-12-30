#ifndef OTHER_IMAGE_H
#define OTHER_IMAGE_H

//#if _WIN32
// image decoder and encoder with wic
//#include "wic_image.h"
//#else // _WIN32
// image decoder and encoder with stb
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_PNM
#define STBI_NO_PIC
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb_image_resize.h"
#include "sr_main.h"
#include "webp_image.h"
#include "apng_image.h"
#include "png_image.h"
#include "jpeg_image.h"
#ifdef SR_ENABLE_CODEC_JXL
#include "jxl_image.h"
#endif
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
#include "gif_image.h"
#include "common_image.h"

static constexpr unsigned long SR_MAX_RESIZE_DIM = 65536UL;
static constexpr uint64_t SR_MAX_RESIZE_BYTES = 2ULL * 1024ULL * 1024ULL * 1024ULL;

static bool check_to_resize(Task& v)
{
    std::list<ncnn::Mat*>::iterator it;

    for (it = v.outImage.begin(); it != v.outImage.end(); it++)
    {
        ncnn::Mat* inimage = *it;
        if (!inimage || inimage->empty()) {
            continue;
        }

        if ((v.toW > 0 && v.toH > 0) && (v.toW != (unsigned long)inimage->w || v.toH != (unsigned long)inimage->h))
        {
            if (v.toW > SR_MAX_RESIZE_DIM || v.toH > SR_MAX_RESIZE_DIM ||
                static_cast<uint64_t>(v.toW) * static_cast<uint64_t>(v.toH) * static_cast<uint64_t>(inimage->elemsize) > SR_MAX_RESIZE_BYTES)
            {
                v.err = "target resize dimensions exceed maximum supported limit";
                v.err_code = "invalid_arg";
                return false;
            }
            if (!sr_check_resize_work_mem(inimage->w, inimage->h, static_cast<int>(v.toW), static_cast<int>(v.toH), inimage->elempack, v.err, v.err_code))
            {
                return false;
            }
            ncnn::Mat* new_mat = new ncnn::Mat();
            new_mat->create((int)v.toW, (int)v.toH, (size_t)inimage->elemsize, inimage->elempack);
            if (new_mat->empty())
            {
                delete new_mat;
                v.err = "failed to allocate resized image buffer";
                v.err_code = "oom";
                return false;
            }
            int alpha_channel = (inimage->elempack == 4) ? 3 : STBIR_ALPHA_CHANNEL_NONE;
            stbir_datatype dtype = sr_is_16bit_mat(*inimage) ? STBIR_TYPE_UINT16 : STBIR_TYPE_UINT8;
            int resize_ok = stbir_resize(inimage->data, inimage->w, inimage->h, 0, new_mat->data, (int)v.toW, (int)v.toH, 0, dtype, inimage->elempack, alpha_channel, 0,
                STBIR_EDGE_CLAMP, STBIR_EDGE_CLAMP,
                STBIR_FILTER_DEFAULT, STBIR_FILTER_DEFAULT,
                STBIR_COLORSPACE_SRGB, nullptr
            );
            if (!resize_ok)
            {
                delete new_mat;
                v.err = "image resize failed";
                v.err_code = "io_error";
                return false;
            }

            inimage->release();
            delete inimage;
            *it = new_mat;
        }
    }
    return true;
}

static bool ensure_8bit_outimage(Task& v)
{
    for (std::list<ncnn::Mat*>::iterator it = v.outImage.begin(); it != v.outImage.end(); ++it)
    {
        ncnn::Mat* src_mat = *it;
        if (!src_mat || src_mat->empty() || !sr_is_16bit_mat(*src_mat))
            continue;

        int channels = src_mat->elempack;
        ncnn::Mat* dst_mat = new ncnn::Mat();
        dst_mat->create(src_mat->w, src_mat->h, static_cast<size_t>(channels), channels);
        if (dst_mat->empty())
        {
            delete dst_mat;
            return false;
        }

        const uint16_t* src = static_cast<const uint16_t*>(src_mat->data);
        uint8_t* dst = static_cast<uint8_t*>(dst_mat->data);
        size_t total = static_cast<size_t>(src_mat->w) * static_cast<size_t>(src_mat->h) * static_cast<size_t>(channels);
        for (size_t i = 0; i < total; ++i)
            dst[i] = sr_u16_to_u8(src[i]);

        src_mat->release();
        delete src_mat;
        *it = dst_mat;
    }
    v.bitDepth = 8;
    return true;
}

bool bmp_save(Task &v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;

    ncnn::Mat& outimage = *v.outImage.front();
    if (outimage.w <= 0 || outimage.h <= 0 ||
        (outimage.elempack != 3 && outimage.elempack != 4) ||
        outimage.elemsize != static_cast<size_t>(outimage.elempack))
        return false;

    // stbi_write_bmp uses signed 32-bit pixel/file offsets internally
    const uint64_t src_bytes = static_cast<uint64_t>(outimage.w) * static_cast<uint64_t>(outimage.h) * static_cast<uint64_t>(outimage.elempack);
    const uint64_t bmp_stride = (static_cast<uint64_t>(outimage.w) * 3ULL + 3ULL) & ~3ULL;
    const uint64_t bmp_total = 54ULL + bmp_stride * static_cast<uint64_t>(outimage.h);
    if (src_bytes > static_cast<uint64_t>(INT_MAX) || bmp_total > static_cast<uint64_t>(INT_MAX))
    {
        v.err = "bmp image exceeds 2GB limit";
        v.err_code = "oom";
        return false;
    }

    WriteData data(outimage.h, outimage.w, outimage.elempack);
    if (data.failed)
        return false;

    int ok = stbi_write_bmp_to_func((stbi_write_func*)write_jpg_to_mem, (void*)&data, outimage.w, outimage.h, outimage.elempack, outimage.data);
    if (!ok || data.failed || data.writeSize == 0 || data.writeSize > static_cast<size_t>(INT_MAX))
        return false;

    v.out = data.detach();
    v.outSize = static_cast<int>(data.writeSize);
    return true;
}

bool png_save(Task& v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;
    ncnn::Mat& outimage = *v.outImage.front();
    if (sr_is_16bit_mat(outimage))
        return png_save_memery(v, outimage.w, outimage.h, outimage.elempack, (const unsigned char*)outimage.data, 16) != 0;
    return spng_save_memery(v, outimage.w, outimage.h, outimage.elempack, (const unsigned char*)outimage.data) != 0;
}

bool jpg_save(Task& v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;
    ncnn::Mat& outimage = *v.outImage.front();
    return jpeg_save_memery(v, outimage.w, outimage.h, outimage.elempack, (const unsigned char*)outimage.data) != 0;
}


bool tga_save(Task& v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;

    ncnn::Mat& outimage = *v.outImage.front();
    if (outimage.w <= 0 || outimage.h <= 0 ||
        (outimage.elempack != 3 && outimage.elempack != 4) ||
        outimage.elemsize != static_cast<size_t>(outimage.elempack))
        return false;

    if (outimage.w > 65535 || outimage.h > 65535)
    {
        v.err = "tga dimensions exceed 65535 limit";
        v.err_code = "invalid_arg";
        return false;
    }

    const uint64_t src_bytes = static_cast<uint64_t>(outimage.w) * static_cast<uint64_t>(outimage.h) * static_cast<uint64_t>(outimage.elempack);
    if (src_bytes > static_cast<uint64_t>(INT_MAX) - 64ULL)
    {
        v.err = "tga image exceeds 2GB limit";
        v.err_code = "oom";
        return false;
    }

    WriteData data(outimage.h, outimage.w, outimage.elempack);
    if (data.failed)
        return false;

    int ok = stbi_write_tga_to_func((stbi_write_func*)write_jpg_to_mem, (void*)&data, outimage.w, outimage.h, outimage.elempack, outimage.data);
    if (!ok || data.failed || data.writeSize == 0 || data.writeSize > static_cast<size_t>(INT_MAX))
        return false;

    v.out = data.detach();
    v.outSize = static_cast<int>(data.writeSize);
    return true;
}

bool to_save(Task &v)
{
    if (!v.save_format.compare("bmp"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        return bmp_save(v);
    }
    else if (!v.save_format.compare("png"))
    {
        if (!check_to_resize(v))
            return false;
        return png_save(v);
    }
    else if (!v.save_format.compare("jpg") || !v.save_format.compare("jpeg"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        return jpg_save(v);
    }
    else if (!v.save_format.compare("webp"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        if (v.outImage.size() <= 1)
            return webp_save(v);
        else
            return webp_save_ani(v);
    }
    else if (!v.save_format.compare("apng"))
    {
        if (!check_to_resize(v))
            return false;
        return apng_save(v);
    }
#ifdef SR_ENABLE_CODEC_JXL
    else if (!v.save_format.compare("jxl"))
    {
        if (!check_to_resize(v))
            return false;
        return jxl_save(v);
    }
#endif
    else if (!v.save_format.compare("gif"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        return gif_save(v);
    }
#if defined(SR_ENABLE_CODEC_AVIF) && defined(SR_ENABLE_AVIF_ENCODE)
    else if (!v.save_format.compare("avif"))
    {
        if (!check_to_resize(v))
            return false;
        return save_avif(v);
    }
#endif
#ifdef SR_ENABLE_CODEC_TIFF
    else if (!v.save_format.compare("tiff") || !v.save_format.compare("tif"))
    {
        if (!check_to_resize(v))
            return false;
        return tiff_save(v);
    }
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
    else if (!v.save_format.compare("jp2"))
    {
        if (!check_to_resize(v))
            return false;
        return jp2_save(v, false);
    }
    else if (!v.save_format.compare("j2k"))
    {
        if (!check_to_resize(v))
            return false;
        return jp2_save(v, true);
    }
#endif
    else if (!v.save_format.compare("ico"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        return ico_save(v);
    }
    else if (!v.save_format.compare("tga"))
    {
        if (!check_to_resize(v))
            return false;
        if (!ensure_8bit_outimage(v))
            return false;
        return tga_save(v);
    }
    return false;
}

bool stbi_xload(Task &v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    bool ok = true;
    int x = 0, y = 0, c = 0;
    int frames = 0;
    int req_comp = 0;
    std::string format;
    stbi__context s;
    stbi__start_mem(&s, (unsigned char *)v.fileDate, v.fileSize);
    int* delays = 0;
    void* pixeldata = 0;
    if (stbi__gif_test(&s))
    {
        int gif_w = 0, gif_h = 0, gif_frames = 0, gif_loop = 1;
        bool gif_alpha = false;
        bool gif_has_dispose_prev = false;
        if (!sr_gif_scan_info(static_cast<const uint8_t*>(v.fileDate), static_cast<size_t>(v.fileSize),
                              gif_w, gif_h, gif_frames, gif_loop, gif_alpha, &gif_has_dispose_prev))
        {
            v.err = "invalid or truncated gif";
            v.err_code = "io_error";
            ok = false;
            goto End;
        }
        if (!sr_check_decode_dims(static_cast<uint64_t>(gif_w), static_cast<uint64_t>(gif_h), v.err, v.err_code))
        {
            ok = false;
            goto End;
        }
        if (!v.first_frame_only && gif_frames > 0)
        {
            uint64_t frame_bytes = static_cast<uint64_t>(gif_w) * static_cast<uint64_t>(gif_h) * 4ULL;
            if (static_cast<uint64_t>(gif_frames) > SR_MAX_BATCH_DECODE_FRAMES ||
                frame_bytes > SR_MAX_BATCH_DECODE_BYTES ||
                static_cast<uint64_t>(gif_frames) > SR_MAX_BATCH_DECODE_BYTES / std::max<uint64_t>(1ULL, frame_bytes))
            {
                v.err = "animated gif decoded frames exceed memory limit";
                v.err_code = "oom";
                ok = false;
                goto End;
            }
        }

        format = "gif";
        v.isAnimated = (gif_frames > 1);
        v.loop_count = gif_loop;

        // Streaming GIF decode directly into ncnn::Mat* (1x peak RAM, avoids stbi__load_gif_main O(N^2) realloc & int32 overflow)
        {
            stbi__gif g;
            std::memset(&g, 0, sizeof(g));
            std::vector<uint8_t> two_back;
            bool has_two_back = false;
            uint64_t total_decoded_bytes = 0;
            bool gif_ok = true;
            int decoded_frames = 0;

            while (true)
            {
                g.delay = 0;
                stbi_uc* u = stbi__gif_load_next(&s, &g, &c, 4, (gif_has_dispose_prev && has_two_back) ? two_back.data() : nullptr);
                if (u == reinterpret_cast<stbi_uc*>(&s))
                    break;
                if (!u || g.w <= 0 || g.h <= 0)
                {
                    gif_ok = false;
                    break;
                }
                if (decoded_frames == 0)
                {
                    if (!sr_check_decode_dims(static_cast<uint64_t>(g.w), static_cast<uint64_t>(g.h), v.err, v.err_code))
                    {
                        gif_ok = false;
                        break;
                    }
                }

                if (!v.first_frame_only && static_cast<uint64_t>(decoded_frames) >= SR_MAX_BATCH_DECODE_FRAMES)
                {
                    v.err = "animated gif decoded frames exceed frame limit";
                    v.err_code = "oom";
                    gif_ok = false;
                    break;
                }
                const size_t pixel_count = static_cast<size_t>(g.w) * static_cast<size_t>(g.h);
                const size_t frame_bytes = pixel_count * 4u;
                if (!v.first_frame_only)
                {
                    if (total_decoded_bytes > SR_MAX_BATCH_DECODE_BYTES - static_cast<uint64_t>(frame_bytes))
                    {
                        v.err = "animated gif decoded frames exceed memory limit";
                        v.err_code = "oom";
                        gif_ok = false;
                        break;
                    }
                    total_decoded_bytes += static_cast<uint64_t>(frame_bytes);
                }

                ncnn::Mat* inimage = new ncnn::Mat();
                inimage->create(g.w, g.h, (size_t)4, 4);
                if (inimage->empty())
                {
                    delete inimage;
                    v.err = "out of memory allocating gif frame";
                    v.err_code = "oom";
                    gif_ok = false;
                    break;
                }
                std::memcpy(inimage->data, u, frame_bytes);
                v.inImage.push_back(inimage);
                v.inFrame.push_back(g.delay > 0 ? g.delay : 0);
                ++decoded_frames;

                if (v.first_frame_only)
                    break;

                if (gif_has_dispose_prev)
                {
                    int cur_dispose = (g.eflags & 0x1C) >> 2;
                    if (cur_dispose == 0 || cur_dispose == 1)
                    {
                        two_back.resize(frame_bytes);
                        std::memcpy(two_back.data(), u, frame_bytes);
                        has_two_back = true;
                    }
                    else if (cur_dispose == 2)
                    {
                        two_back.resize(frame_bytes);
                        std::memcpy(two_back.data(), u, frame_bytes);
                        if (g.history && g.background)
                        {
                            for (size_t pi = 0; pi < pixel_count; ++pi)
                            {
                                if (g.history[pi] != 0)
                                    std::memcpy(two_back.data() + pi * 4u, g.background + pi * 4u, 4u);
                            }
                        }
                        has_two_back = true;
                    }
                }
            }

            if (g.out) STBI_FREE(g.out);
            if (g.history) STBI_FREE(g.history);
            if (g.background) STBI_FREE(g.background);

            if (!gif_ok || decoded_frames <= 0)
            {
                v.clear_in_image();
                v.inFrame.clear();
                ok = false;
                goto End;
            }
            if (!v.first_frame_only)
                v.isAnimated = (decoded_frames > 1);
        }
    }
    else
    {
        stbi__result_info ri;
        std::memset(&ri, 0, sizeof(ri));
        ri.bits_per_channel = 8;
        ri.channel_order = STBI_ORDER_RGB;
        ri.num_channels = 0;

        int info_x = 0, info_y = 0, info_c = 0;
        if (stbi_info_from_memory(static_cast<const stbi_uc*>(v.fileDate), v.fileSize, &info_x, &info_y, &info_c))
        {
            // stbi__bmp_info returns negative height for top-down BMPs
            const uint64_t abs_x = (info_x < 0) ? 0ULL : static_cast<uint64_t>(info_x);
            const uint64_t abs_y = (info_y < 0)
                ? ((info_y == INT_MIN) ? (static_cast<uint64_t>(INT_MAX) + 1ULL) : static_cast<uint64_t>(-static_cast<int64_t>(info_y)))
                : static_cast<uint64_t>(info_y);
            if (!sr_check_decode_dims(abs_x, abs_y, v.err, v.err_code))
            {
                ok = false;
                goto End;
            }
        }

        bool tga_flip_x = false;
        if (stbi__jpeg_test(&s)) { pixeldata = stbi__jpeg_load(&s, &x, &y, &c, req_comp, &ri); format = "jpg"; }
        else if (stbi__png_test(&s)) { pixeldata = stbi__png_load(&s, &x, &y, &c, req_comp, &ri); format = "png"; }
        else if (stbi__bmp_test(&s))
        {
            // Pre-validate BMP header offsets to guard against stbi__bmp_load assertions / negative psize
            const uint8_t* raw_bmp = static_cast<const uint8_t*>(v.fileDate);
            const size_t bmp_len = static_cast<size_t>(v.fileSize);
            bool bmp_hdr_ok = false;
            if (bmp_len >= 26)
            {
                const uint32_t bf_off = static_cast<uint32_t>(raw_bmp[10]) |
                    (static_cast<uint32_t>(raw_bmp[11]) << 8) |
                    (static_cast<uint32_t>(raw_bmp[12]) << 16) |
                    (static_cast<uint32_t>(raw_bmp[13]) << 24);
                const uint32_t dib_sz = static_cast<uint32_t>(raw_bmp[14]) |
                    (static_cast<uint32_t>(raw_bmp[15]) << 8) |
                    (static_cast<uint32_t>(raw_bmp[16]) << 16) |
                    (static_cast<uint32_t>(raw_bmp[17]) << 24);
                if (dib_sz == 12 || dib_sz == 40 || dib_sz == 52 || dib_sz == 56 || dib_sz == 108 || dib_sz == 124)
                {
                    const uint64_t min_hdr = 14ULL + static_cast<uint64_t>(dib_sz);
                    if (bmp_len >= min_hdr && bf_off >= min_hdr && bf_off <= bmp_len)
                        bmp_hdr_ok = true;
                }
            }
            if (!bmp_hdr_ok) { ok = false; goto End; }
            pixeldata = stbi__bmp_load(&s, &x, &y, &c, req_comp, &ri);
            format = "bmp";
        }
        else
        {
            const uint8_t* raw_bytes = static_cast<const uint8_t*>(v.fileDate);
            const size_t raw_len = static_cast<size_t>(v.fileSize);
            bool psd_sig = false;
            SrPsdHeaderInfo psd_info;
            if (sr_parse_psd_header(raw_bytes, raw_len, psd_info, psd_sig, v.err, v.err_code))
            {
                if (!sr_check_decode_dims(static_cast<uint64_t>(psd_info.width), static_cast<uint64_t>(psd_info.height), v.err, v.err_code))
                {
                    ok = false;
                    goto End;
                }
                pixeldata = stbi__psd_load(&s, &x, &y, &c, req_comp, &ri, 8);
                format = "psd";
                if (!pixeldata && v.err.empty())
                {
                    v.err = "failed to decode psd composite image (ensure Maximize Compatibility is enabled)";
                    v.err_code = "unsupported";
                }
            }
            else if (psd_sig)
            {
                ok = false;
                goto End;
            }
            else
            {
                SrTgaHeaderInfo tga_info;
                if (sr_parse_tga_header(raw_bytes, raw_len, tga_info))
                {
                    if (!sr_check_decode_dims(static_cast<uint64_t>(tga_info.width), static_cast<uint64_t>(tga_info.height), v.err, v.err_code))
                    {
                        ok = false;
                        goto End;
                    }
                    pixeldata = stbi__tga_load(&s, &x, &y, &c, req_comp, &ri);
                    format = "tga";
                    tga_flip_x = tga_info.flipHorizontal;
                }
            }
        }
        if (!pixeldata || x <= 0 || y <= 0 || c <= 0) { ok = false; goto End; }
        v.isAnimated = false;
        v.loop_count = 1;
        if (ri.bits_per_channel != 8)
        {
            STBI_ASSERT(ri.bits_per_channel == 16);
            pixeldata = stbi__convert_16_to_8((stbi__uint16*)pixeldata, x, y, c);
            if (!pixeldata) { ok = false; goto End; }
            ri.bits_per_channel = 8;
        }

        if (c == 1)
        {
            stbi_image_free(pixeldata);
            int orig_c = 0;
            pixeldata = stbi_load_from_memory((unsigned char*)v.fileDate, v.fileSize, &x, &y, &orig_c, 3);
            c = 3;
        }
        else if (c == 2)
        {
            // grayscale + alpha -> rgba
            stbi_image_free(pixeldata);
            int orig_c = 0;
            pixeldata = stbi_load_from_memory((unsigned char*)v.fileDate, v.fileSize, &x, &y, &orig_c, 4);
            c = 4;
        }

        if (!pixeldata || x <= 0 || y <= 0 || (c != 3 && c != 4)) { ok = false; goto End; }
        if (tga_flip_x && x > 1)
        {
            unsigned char* pixBytes = static_cast<unsigned char*>(pixeldata);
            const size_t rowStride = static_cast<size_t>(x) * static_cast<size_t>(c);
            for (int row = 0; row < y; ++row)
            {
                unsigned char* rowPtr = pixBytes + static_cast<size_t>(row) * rowStride;
                for (int lx = 0, rx = x - 1; lx < rx; ++lx, --rx)
                {
                    unsigned char* lp = rowPtr + static_cast<size_t>(lx) * static_cast<size_t>(c);
                    unsigned char* rp = rowPtr + static_cast<size_t>(rx) * static_cast<size_t>(c);
                    for (int ch = 0; ch < c; ++ch)
                    {
                        std::swap(lp[ch], rp[ch]);
                    }
                }
            }
        }
        ncnn::Mat *inimage = new ncnn::Mat();
        inimage->create(x, y, (size_t)c, c);
        if (inimage->empty())
        {
            delete inimage;
            ok = false;
            goto End;
        }
        std::memcpy(inimage->data, pixeldata, static_cast<size_t>(x) * static_cast<size_t>(y) * static_cast<size_t>(c));
        v.inImage.push_back(inimage);
        v.inFrame.push_back(100);
    }
End:
    if (ok)
    {
        v.bitDepth = 8;
        v.inBitDepth = 8;
        if (v.save_format.length() == 0)
            v.save_format = (format == "psd") ? "png" : format;
        v.load_format = format;
    }

    if (pixeldata) stbi_image_free(pixeldata);
    if (delays) stbi_image_free(delays);
    return ok;
}
//STBIDEF stbi_uc* stbi_xload(char const* filename, int** delays, int* width, int* height, int* frames, int* nrChannels)
//{
//    unsigned char* result;
//    stbi__context s;
//    result = stbi_load_gif_from_memory(filename, delays, width, height, frames, nrChannels, 0);
//
//    return result;
//}

bool to_load(Task& v)
{
    bool isSuc = load_webp(v);
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_apng(v);
    }
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_jpeg(v);
    }
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_spng(v);
    }
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_png(v);
    }
#ifdef SR_ENABLE_CODEC_JXL
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_jxl(v);
    }
#endif
#ifdef SR_ENABLE_CODEC_AVIF
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_avif(v);
    }
#endif
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_heif(v);
    }
#ifdef SR_ENABLE_CODEC_TIFF
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_tiff(v);
    }
#endif
#ifdef SR_ENABLE_CODEC_OPENJPEG
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_jp2(v);
    }
#endif
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_ico(v);
    }
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = load_pnm(v);
    }
    if (!isSuc && v.err_code != "oom" && v.err_code != "unsupported")
    {
        isSuc = stbi_xload(v);
        if (!isSuc && v.err.empty())
        {
            const char* err = stbi_failure_reason();
            if (err && err[0] != '\0')
            {
                v.err = err;
            }
        }
    }
    return isSuc;
}
#endif