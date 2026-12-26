#ifndef WEBP_IMAGE_H
#define WEBP_IMAGE_H

// webp image decoder and encoder with libwebp
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits.h>
#include "webp/decode.h"
#include "webp/encode.h"
#include "webp/demux.h"
#include "webp/mux.h"
#include "common_image.h"

static inline bool is_webp_data(const void* data, int size)
{
    if (!data || size < 12)
        return false;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    return std::memcmp(bytes, "RIFF", 4) == 0 && std::memcmp(bytes + 8, "WEBP", 4) == 0;
}

static inline bool webp_init_config(WebPConfig& config, int webp_quality, bool use_threads = false)
{
    if (webp_quality >= 100)
    {
        if (!WebPConfigInit(&config))
            return false;
        config.lossless = 1;
        config.quality = 75.0f;
        config.method = 4;
        config.thread_level = use_threads ? 1 : 0;
        return WebPValidateConfig(&config) != 0;
    }
    float quality = static_cast<float>(webp_quality < 0 ? 0 : webp_quality);
    if (!WebPConfigPreset(&config, WEBP_PRESET_DEFAULT, quality))
        return false;
    config.lossless = 0;
    config.thread_level = use_threads ? 1 : 0;
    return WebPValidateConfig(&config) != 0;
}

static inline void webp_extract_icc(const WebPDemuxer* demux, uint32_t flags, std::vector<uint8_t>& out_icc)
{
    if (!demux || !(flags & ICCP_FLAG))
        return;
    WebPChunkIterator chunk_iter;
    if (WebPDemuxGetChunk(demux, "ICCP", 1, &chunk_iter))
    {
        if (sr_is_valid_rgb_icc(chunk_iter.chunk.bytes, chunk_iter.chunk.size))
        {
            out_icc.assign(chunk_iter.chunk.bytes, chunk_iter.chunk.bytes + chunk_iter.chunk.size);
        }
        WebPDemuxReleaseChunkIterator(&chunk_iter);
    }
}

static inline void webp_attach_icc(uint8_t** data, size_t* size, const std::vector<uint8_t>& icc)
{
    if (!data || !*data || !size || *size == 0 || icc.empty() || !sr_is_valid_rgb_icc(icc.data(), icc.size()))
        return;
    WebPData bitstream = { *data, *size };
    WebPMux* mux = WebPMuxCreate(&bitstream, 0);
    if (!mux)
        return;
    WebPData icc_chunk = { icc.data(), icc.size() };
    WebPData assembled;
    WebPDataInit(&assembled);
    if (WebPMuxSetChunk(mux, "ICCP", &icc_chunk, 0) == WEBP_MUX_OK &&
        WebPMuxAssemble(mux, &assembled) == WEBP_MUX_OK &&
        assembled.bytes != nullptr && assembled.size > 0 &&
        assembled.size <= static_cast<size_t>(INT_MAX))
    {
        WebPFree(*data);
        *data = const_cast<uint8_t*>(assembled.bytes);
        *size = assembled.size;
    }
    else
    {
        WebPDataClear(&assembled);
    }
    WebPMuxDelete(mux);
}

static bool load_webp_ani_impl(Task& v, bool has_alpha, int orientation, uint32_t canvas_w = 0, uint32_t canvas_h = 0)
{
    bool ok = false;
    uint32_t frame_index = 0;
    int prev_frame_timestamp = 0;
    WebPAnimDecoder* dec = NULL;
    WebPAnimInfo anim_info;
    WebPAnimDecoderOptions opt;
    const int out_channels = has_alpha ? 4 : 3;

    if (!WebPAnimDecoderOptionsInit(&opt))
        return false;

    const WebPData webp_data = { static_cast<const uint8_t*>(v.fileDate), static_cast<size_t>(v.fileSize) };
    opt.color_mode = MODE_RGBA;
    opt.use_threads = (sr_calc_decode_threads(canvas_w, canvas_h, SrDecodeCodec::WEBP) > 1) ? 1 : 0;
    dec = WebPAnimDecoderNew(&webp_data, &opt);
    if (dec == NULL)
        goto End;

    if (!WebPAnimDecoderGetInfo(dec, &anim_info))
    {
        fprintf(stderr, "Error getting global info about the animation\n");
        goto End;
    }

    if (!sr_check_decode_dims(anim_info.canvas_width, anim_info.canvas_height, v.err, v.err_code))
    {
        goto End;
    }

    if (!v.first_frame_only)
    {
        uint64_t total_frames = anim_info.frame_count > 0 ? anim_info.frame_count : 1u;
        uint64_t frame_bytes = static_cast<uint64_t>(anim_info.canvas_width) *
                               static_cast<uint64_t>(anim_info.canvas_height) *
                               static_cast<uint64_t>(out_channels);
        if (total_frames > SR_MAX_BATCH_DECODE_FRAMES ||
            frame_bytes > SR_MAX_BATCH_DECODE_BYTES ||
            total_frames > SR_MAX_BATCH_DECODE_BYTES / std::max<uint64_t>(1ULL, frame_bytes))
        {
            v.err = "animated webp decoded frames exceed memory limit";
            v.err_code = "oom";
            goto End;
        }
    }

    v.isAnimated = (anim_info.frame_count > 1);
    v.loop_count = (anim_info.frame_count <= 1) ? 1 : sr_clamp_u32_to_int(anim_info.loop_count);

    while (WebPAnimDecoderHasMoreFrames(dec))
    {
        uint8_t* frame_rgba = NULL;
        int timestamp = 0;

        if (!WebPAnimDecoderGetNext(dec, &frame_rgba, &timestamp) || !frame_rgba)
        {
            fprintf(stderr, "Error decoding frame #%u\n", frame_index);
            goto End;
        }
        if (!v.first_frame_only && frame_index >= SR_MAX_BATCH_DECODE_FRAMES)
        {
            v.err = "animated webp decoded frames exceed frame limit";
            v.err_code = "oom";
            goto End;
        }

        int duration = timestamp - prev_frame_timestamp;
        if (duration < 0)
            duration = 0;

        ncnn::Mat* inimage = new ncnn::Mat();
        inimage->create(static_cast<int>(anim_info.canvas_width),
                        static_cast<int>(anim_info.canvas_height),
                        static_cast<size_t>(out_channels),
                        out_channels);
        if (inimage->empty())
        {
            delete inimage;
            v.err = "out of memory allocating webp frame";
            v.err_code = "oom";
            goto End;
        }

        const size_t num_pixels = static_cast<size_t>(anim_info.canvas_width) * static_cast<size_t>(anim_info.canvas_height);
        if (out_channels == 4)
        {
            std::memcpy(inimage->data, frame_rgba, num_pixels * 4);
        }
        else
        {
            const uint8_t* src = frame_rgba;
            uint8_t* dst = static_cast<uint8_t*>(inimage->data);
            for (size_t p = 0; p < num_pixels; ++p)
            {
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                src += 4;
                dst += 3;
            }
        }

        if (orientation != 1)
        {
            int out_w = inimage->w;
            int out_h = inimage->h;
            uint8_t* rotated = apply_orientation(static_cast<const uint8_t*>(inimage->data), out_w, out_h, out_channels, orientation);
            if (!rotated)
            {
                delete inimage;
                v.err = "out of memory rotating webp frame";
                v.err_code = "oom";
                goto End;
            }
            {
                ncnn::Mat* rotated_mat = new ncnn::Mat();
                rotated_mat->create(out_w, out_h, static_cast<size_t>(out_channels), out_channels);
                if (rotated_mat->empty())
                {
                    free(rotated);
                    delete rotated_mat;
                    delete inimage;
                    v.err = "out of memory rotating webp frame";
                    v.err_code = "oom";
                    goto End;
                }
                std::memcpy(rotated_mat->data, rotated,
                            static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * static_cast<size_t>(out_channels));
                free(rotated);
                delete inimage;
                inimage = rotated_mat;
            }
        }

        v.inImage.push_back(inimage);
        v.inFrame.push_back(duration);

        ++frame_index;
        prev_frame_timestamp = timestamp;
        if (v.first_frame_only)
            break;
    }

    if (frame_index == 0)
        goto End;

    if (v.save_format.length() == 0) v.save_format = "webp";
    v.load_format = "webp";
    ok = true;

End:
    if (!ok)
    {
        v.clear_in_image();
        v.inFrame.clear();
    }
    if (dec)
        WebPAnimDecoderDelete(dec);
    return ok;
}

bool load_webp_ani(Task& v)
{
    if (!is_webp_data(v.fileDate, v.fileSize))
        return false;

    const WebPData webp_data = { static_cast<const uint8_t*>(v.fileDate), static_cast<size_t>(v.fileSize) };
    WebPDemuxer* demux = WebPDemux(&webp_data);
    if (!demux)
        return false;

    uint32_t flags = WebPDemuxGetI(demux, WEBP_FF_FORMAT_FLAGS);
    uint32_t canvas_w = WebPDemuxGetI(demux, WEBP_FF_CANVAS_WIDTH);
    uint32_t canvas_h = WebPDemuxGetI(demux, WEBP_FF_CANVAS_HEIGHT);
    std::vector<uint8_t> icc;
    webp_extract_icc(demux, flags, icc);
    int orientation = 1;
    if (v.auto_transfom && (flags & EXIF_FLAG))
    {
        WebPChunkIterator chunk_iter;
        if (WebPDemuxGetChunk(demux, "EXIF", 1, &chunk_iter))
        {
            orientation = get_exif_orientation(chunk_iter.chunk.bytes, chunk_iter.chunk.size);
            WebPDemuxReleaseChunkIterator(&chunk_iter);
        }
    }
    WebPDemuxDelete(demux);
    if (!load_webp_ani_impl(v, (flags & ALPHA_FLAG) != 0, orientation, canvas_w, canvas_h))
        return false;
    v.iccProfile.swap(icc);
    v.bitDepth = 8;
    v.inBitDepth = 8;
    return true;
}

bool load_webp(Task& v)
{
    if (!is_webp_data(v.fileDate, v.fileSize))
        return false;

    const WebPData webp_data = { static_cast<const uint8_t*>(v.fileDate), static_cast<size_t>(v.fileSize) };
    WebPDemuxer* demux = WebPDemux(&webp_data);
    if (!demux)
        return false;

    uint32_t flags = WebPDemuxGetI(demux, WEBP_FF_FORMAT_FLAGS);
    std::vector<uint8_t> icc;
    webp_extract_icc(demux, flags, icc);
    int orientation = 1;
    if (v.auto_transfom && (flags & EXIF_FLAG))
    {
        WebPChunkIterator chunk_iter;
        if (WebPDemuxGetChunk(demux, "EXIF", 1, &chunk_iter))
        {
            orientation = get_exif_orientation(chunk_iter.chunk.bytes, chunk_iter.chunk.size);
            WebPDemuxReleaseChunkIterator(&chunk_iter);
        }
    }
    if (flags & ANIMATION_FLAG)
    {
        bool has_alpha = (flags & ALPHA_FLAG) != 0;
        uint32_t anim_w = WebPDemuxGetI(demux, WEBP_FF_CANVAS_WIDTH);
        uint32_t anim_h = WebPDemuxGetI(demux, WEBP_FF_CANVAS_HEIGHT);
        WebPDemuxDelete(demux);
        if (!load_webp_ani_impl(v, has_alpha, orientation, anim_w, anim_h))
            return false;
        v.iccProfile.swap(icc);
        v.bitDepth = 8;
        v.inBitDepth = 8;
        return true;
    }

    uint32_t canvas_w = WebPDemuxGetI(demux, WEBP_FF_CANVAS_WIDTH);
    uint32_t canvas_h = WebPDemuxGetI(demux, WEBP_FF_CANVAS_HEIGHT);
    int channels = (flags & ALPHA_FLAG) ? 4 : 3;
    WebPDemuxDelete(demux);

    if (!sr_check_decode_dims(canvas_w, canvas_h, v.err, v.err_code))
    {
        return false;
    }

    int width = static_cast<int>(canvas_w);
    int height = static_cast<int>(canvas_h);
    const bool swap_orig = (orientation >= 5 && orientation <= 8);
    const int orig_disp_w = swap_orig ? height : width;
    const int orig_disp_h = swap_orig ? width : height;

    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config))
        return false;

    if (v.decode_max_edge > 0 || v.decode_max_w > 0 || v.decode_max_h > 0)
    {
        double scale = 1.0;
        if (v.decode_max_edge > 0)
        {
            int max_dim = std::max(orig_disp_w, orig_disp_h);
            if (max_dim > v.decode_max_edge)
                scale = std::min(scale, static_cast<double>(v.decode_max_edge) / static_cast<double>(max_dim));
        }
        if (v.decode_max_w > 0 && orig_disp_w > v.decode_max_w)
            scale = std::min(scale, static_cast<double>(v.decode_max_w) / static_cast<double>(orig_disp_w));
        if (v.decode_max_h > 0 && orig_disp_h > v.decode_max_h)
            scale = std::min(scale, static_cast<double>(v.decode_max_h) / static_cast<double>(orig_disp_h));
        if (scale < 1.0)
        {
            int dst_disp_w = std::max(1, static_cast<int>(orig_disp_w * scale + 0.5));
            int dst_disp_h = std::max(1, static_cast<int>(orig_disp_h * scale + 0.5));
            int dec_w = swap_orig ? dst_disp_h : dst_disp_w;
            int dec_h = swap_orig ? dst_disp_w : dst_disp_h;
            if (dec_w < width || dec_h < height)
            {
                config.options.use_scaling = 1;
                config.options.scaled_width = dec_w;
                config.options.scaled_height = dec_h;
                width = dec_w;
                height = dec_h;
            }
        }
    }

    size_t stride = static_cast<size_t>(width) * static_cast<size_t>(channels);
    if (stride > static_cast<size_t>(INT_MAX))
        return false;
    size_t buf_size = stride * static_cast<size_t>(height);

    ncnn::Mat* inimage = new ncnn::Mat();
    inimage->create(width, height, static_cast<size_t>(channels), channels);
    if (inimage->empty())
    {
        delete inimage;
        return false;
    }

    config.output.colorspace = (channels == 4) ? MODE_RGBA : MODE_RGB;
    config.output.u.RGBA.stride = static_cast<int>(stride);
    config.output.u.RGBA.size = buf_size;
    config.output.u.RGBA.rgba = static_cast<uint8_t*>(inimage->data);
    config.output.is_external_memory = 1;
    config.options.use_threads = (sr_calc_decode_threads(canvas_w, canvas_h, SrDecodeCodec::WEBP) > 1) ? 1 : 0;

    VP8StatusCode code = WebPDecode(static_cast<const uint8_t*>(v.fileDate), static_cast<size_t>(v.fileSize), &config);
    WebPFreeDecBuffer(&config.output);

    if (code != VP8_STATUS_OK)
    {
        delete inimage;
        return false;
    }

    if (orientation != 1)
    {
        int out_w = width;
        int out_h = height;
        uint8_t* rotated = apply_orientation(static_cast<const uint8_t*>(inimage->data), out_w, out_h, channels, orientation);
        if (rotated != nullptr)
        {
            ncnn::Mat* rotated_mat = new ncnn::Mat();
            rotated_mat->create(out_w, out_h, static_cast<size_t>(channels), channels);
            if (rotated_mat->empty())
            {
                free(rotated);
                delete rotated_mat;
                delete inimage;
                return false;
            }
            std::memcpy(rotated_mat->data, rotated,
                        static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * static_cast<size_t>(channels));
            free(rotated);
            delete inimage;
            inimage = rotated_mat;
        }
    }

    v.orig_width = orig_disp_w;
    v.orig_height = orig_disp_h;
    v.iccProfile.swap(icc);
    v.bitDepth = 8;
    v.inBitDepth = 8;
    v.isAnimated = false;
    v.loop_count = 1;
    v.inImage.push_back(inimage);
    v.inFrame.push_back(100);
    if (v.save_format.length() == 0) v.save_format = "webp";
    v.load_format = "webp";
    return true;
}

size_t webp_encode(ncnn::Mat& outimage, int webp_quality, uint8_t** out)
{
    if (!out)
        return 0;
    *out = nullptr;

    if (outimage.empty() || outimage.w <= 0 || outimage.h <= 0)
        return 0;
    if (outimage.w > WEBP_MAX_DIMENSION || outimage.h > WEBP_MAX_DIMENSION)
        return 0;
    if (outimage.elemsize != 3 && outimage.elemsize != 4)
        return 0;

    WebPConfig config;
    const bool use_threads = sr_calc_encode_threads(
        static_cast<uint64_t>(outimage.w), static_cast<uint64_t>(outimage.h), 1, SrDecodeCodec::WEBP) > 1;
    if (!webp_init_config(config, webp_quality, use_threads))
        return 0;

    WebPPicture pic;
    if (!WebPPictureInit(&pic))
        return 0;

    pic.use_argb = config.lossless ? 1 : 0;
    pic.width = outimage.w;
    pic.height = outimage.h;

    int stride = outimage.w * static_cast<int>(outimage.elemsize);
    int import_ok = (outimage.elemsize == 3)
        ? WebPPictureImportRGB(&pic, static_cast<const uint8_t*>(outimage.data), stride)
        : WebPPictureImportRGBA(&pic, static_cast<const uint8_t*>(outimage.data), stride);
    if (!import_ok)
    {
        WebPPictureFree(&pic);
        return 0;
    }

    WebPMemoryWriter wrt;
    WebPMemoryWriterInit(&wrt);
    pic.writer = WebPMemoryWrite;
    pic.custom_ptr = &wrt;

    int ok = WebPEncode(&config, &pic);
    WebPPictureFree(&pic);

    if (!ok)
    {
        WebPMemoryWriterClear(&wrt);
        return 0;
    }

    *out = wrt.mem;
    return wrt.size;
}

bool webp_save_ani(Task& v)
{
    if (v.outImage.empty())
        return false;

    ncnn::Mat* first_ptr = *v.outImage.begin();
    if (!first_ptr || first_ptr->empty() || first_ptr->w <= 0 || first_ptr->h <= 0 ||
        (first_ptr->elemsize != 3 && first_ptr->elemsize != 4))
    {
        return false;
    }

    int canvas_w = first_ptr->w;
    int canvas_h = first_ptr->h;
    if (canvas_w > WEBP_MAX_DIMENSION || canvas_h > WEBP_MAX_DIMENSION)
    {
        v.err = "webp dimension exceeds 16383 limit";
        return false;
    }

    WebPConfig config;
    const bool use_threads = sr_calc_encode_threads(
        static_cast<uint64_t>(canvas_w), static_cast<uint64_t>(canvas_h), v.outImage.size(), SrDecodeCodec::WEBP) > 1;
    if (!webp_init_config(config, v.webp_quality, use_threads))
        return false;

    WebPAnimEncoderOptions anim_options;
    if (!WebPAnimEncoderOptionsInit(&anim_options))
        return false;
    anim_options.anim_params.bgcolor = 0;
    // Clamp finite loop counts > 65535 to the maximum WebP finite loop count (65535)
    // instead of turning finite playback into infinite (0).
    anim_options.anim_params.loop_count = (v.loop_count <= 0) ? 0 : std::min(65535, v.loop_count);

    WebPAnimEncoder* enc = WebPAnimEncoderNew(canvas_w, canvas_h, &anim_options);
    if (!enc)
        return false;

    bool ok = false;
    int64_t timestamp_ms = 0;
    WebPData outputData;
    WebPDataInit(&outputData);

    std::list<ncnn::Mat*>::iterator i = v.outImage.begin();
    std::list<int>::iterator j = v.inFrame.begin();
    for (; i != v.outImage.end(); ++i)
    {
        if (!*i || (*i)->empty())
            goto End;

        ncnn::Mat& frame = **i;
        if (frame.w <= 0 || frame.h <= 0 || frame.w > WEBP_MAX_DIMENSION || frame.h > WEBP_MAX_DIMENSION ||
            (frame.elemsize != 3 && frame.elemsize != 4))
            goto End;

        int duration = 100;
        if (j != v.inFrame.end())
        {
            duration = (*j > 0) ? *j : 0;
            ++j;
        }

        WebPPicture pic;
        if (!WebPPictureInit(&pic))
            goto End;

        // WebPAnimEncoderAdd works in ARGB internally; importing directly avoids lossy YUV->ARGB conversion
        pic.use_argb = 1;
        pic.width = frame.w;
        pic.height = frame.h;

        int stride = frame.w * static_cast<int>(frame.elemsize);
        int import_ok = (frame.elemsize == 3)
            ? WebPPictureImportRGB(&pic, static_cast<const uint8_t*>(frame.data), stride)
            : WebPPictureImportRGBA(&pic, static_cast<const uint8_t*>(frame.data), stride);
        if (!import_ok)
        {
            WebPPictureFree(&pic);
            goto End;
        }

        if (pic.width != canvas_w || pic.height != canvas_h)
        {
            if (!WebPPictureRescale(&pic, canvas_w, canvas_h))
            {
                WebPPictureFree(&pic);
                goto End;
            }
        }

        int add_ok = WebPAnimEncoderAdd(enc, &pic, static_cast<int>(timestamp_ms), &config);
        WebPPictureFree(&pic);
        if (!add_ok)
            goto End;

        timestamp_ms += static_cast<int64_t>(duration);
        if (timestamp_ms > static_cast<int64_t>(INT_MAX))
            timestamp_ms = static_cast<int64_t>(INT_MAX);
    }

    if (!WebPAnimEncoderAdd(enc, NULL, static_cast<int>(timestamp_ms), NULL))
        goto End;

    if (!WebPAnimEncoderAssemble(enc, &outputData))
        goto End;

    if (outputData.size == 0 || outputData.size > static_cast<size_t>(INT_MAX))
    {
        v.err = "encoded webp exceeds 2GB limit";
        v.err_code = "oom";
        goto End;
    }

    {
        uint8_t* out_bytes = const_cast<uint8_t*>(outputData.bytes);
        size_t out_size = outputData.size;
        webp_attach_icc(&out_bytes, &out_size, v.iccProfile);
        if (out_size == 0 || out_size > static_cast<size_t>(INT_MAX))
        {
            if (out_bytes && out_bytes != outputData.bytes)
                WebPFree(out_bytes);
            v.err = "encoded webp exceeds 2GB limit";
            v.err_code = "oom";
            goto End;
        }
        v.out = (void*)out_bytes;
        v.outSize = static_cast<int>(out_size);
    }
    ok = true;

End:
    if (!ok)
        WebPDataClear(&outputData);
    WebPAnimEncoderDelete(enc);
    return ok;
}

bool webp_save(Task& v)
{
    if (v.outImage.empty())
        return false;

    ncnn::Mat* out_ptr = *v.outImage.begin();
    if (!out_ptr || out_ptr->empty())
        return false;

    ncnn::Mat& outimage = *out_ptr;
    if (outimage.elemsize != 3 && outimage.elemsize != 4)
        return false;
    if (outimage.w > WEBP_MAX_DIMENSION || outimage.h > WEBP_MAX_DIMENSION)
    {
        v.err = "webp dimension exceeds 16383 limit";
        return false;
    }

    uint8_t* output = nullptr;
    size_t length = webp_encode(outimage, v.webp_quality, &output);
    if (length == 0 || !output)
        return false;

    webp_attach_icc(&output, &length, v.iccProfile);
    if (length == 0 || length > static_cast<size_t>(INT_MAX))
    {
        WebPFree(output);
        v.err = "encoded webp exceeds 2GB limit";
        v.err_code = "oom";
        return false;
    }

    v.out = (void*)output;
    v.outSize = static_cast<int>(length);
    return true;
}

#endif // WEBP_IMAGE_H
