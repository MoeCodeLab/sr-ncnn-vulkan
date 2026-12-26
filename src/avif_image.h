#ifndef AVIF_IMAGE_H
#define AVIF_IMAGE_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <vector>
#include <avif/avif.h>
#include "common_image.h"

static inline bool sr_is_avif_candidate(const uint8_t* data, size_t size, bool& is_strict_avif_brand)
{
    is_strict_avif_brand = false;
    if (!data || size < 12)
        return false;

    const avifROData ro = { data, size };
    if (avifPeekCompatibleFileType(&ro))
    {
        is_strict_avif_brand = true;
        return true;
    }

    // Fallback check for mif1/miaf ISOBMFF containers carrying AV1 items without 'avif'/'avis' brand.
    // Reject obvious HEIC/HEVC/MP4 major brands quickly.
    if (std::memcmp(data + 4, "ftyp", 4) != 0)
        return false;

    uint32_t raw_box_size = sr_read_be32(data);
    uint32_t box_size = 0;
    if (raw_box_size == 0)
        box_size = static_cast<uint32_t>(std::min<size_t>(size, 64u));
    else if (raw_box_size < 12)
        return false;
    else
        box_size = static_cast<uint32_t>(std::min<size_t>(raw_box_size, std::min<size_t>(size, 64u)));

    const uint8_t* major = data + 8;
    if (std::memcmp(major, "heic", 4) == 0 || std::memcmp(major, "heix", 4) == 0 ||
        std::memcmp(major, "hevc", 4) == 0 || std::memcmp(major, "hevx", 4) == 0 ||
        std::memcmp(major, "msf1", 4) == 0 || std::memcmp(major, "mp41", 4) == 0 ||
        std::memcmp(major, "mp42", 4) == 0 || std::memcmp(major, "isom", 4) == 0)
    {
        return false;
    }

    if (std::memcmp(major, "mif1", 4) == 0 || std::memcmp(major, "miaf", 4) == 0)
        return true;

    for (uint32_t off = 16; off + 4 <= box_size; off += 4)
    {
        if (std::memcmp(data + off, "mif1", 4) == 0 || std::memcmp(data + off, "miaf", 4) == 0)
            return true;
    }
    return false;
}

// Compute effective EXIF orientation (1..8) from AVIF irot/imir per ISO/IEC 23008-22 (MIAF) §7.3.6.7.
// Order: clap -> irot (CCW angle*90) -> imir (axis 0 = vertical/EXIF 4, axis 1 = horizontal/EXIF 2).
// Only falls back to EXIF orientation when neither irot nor imir is present.
static inline int sr_avif_compute_orientation(const avifImage* image)
{
    if (!image)
        return 1;

    const bool has_irot = (image->transformFlags & AVIF_TRANSFORM_IROT) != 0;
    const bool has_imir = (image->transformFlags & AVIF_TRANSFORM_IMIR) != 0;

    if (has_irot || has_imir)
    {
        const uint8_t angle = has_irot ? (image->irot.angle & 3u) : 0u;
        if (!has_imir)
        {
            static const int kRotOnly[4] = { 1, 8, 3, 6 };
            return kRotOnly[angle];
        }
        if (image->imir.axis == 0)
        {
            // Top-bottom flip (EXIF 4) applied after irot
            static const int kRotThenVFlip[4] = { 4, 5, 2, 7 };
            return kRotThenVFlip[angle];
        }
        // Left-right flip (EXIF 2) applied after irot
        static const int kRotThenHFlip[4] = { 2, 7, 4, 5 };
        return kRotThenHFlip[angle];
    }

    if (image->exif.data && image->exif.size > 0)
    {
        return get_exif_orientation(image->exif.data, image->exif.size);
    }
    return 1;
}

static inline void sr_avif_compute_crop_rect(const avifImage* image, avifCropRect& cropRect)
{
    cropRect.x = 0;
    cropRect.y = 0;
    cropRect.width = image ? image->width : 0;
    cropRect.height = image ? image->height : 0;
    if (!image || image->width == 0 || image->height == 0)
        return;

    if (image->transformFlags & AVIF_TRANSFORM_CLAP)
    {
        avifCropRect parsed;
        avifDiagnostics diag;
        std::memset(&diag, 0, sizeof(diag));
        if (avifCropRectFromCleanApertureBox(&parsed, &image->clap, image->width, image->height, &diag) &&
            parsed.width > 0 && parsed.height > 0 &&
            parsed.x <= image->width && parsed.y <= image->height &&
            parsed.width <= image->width - parsed.x &&
            parsed.height <= image->height - parsed.y)
        {
            cropRect = parsed;
        }
    }
}

static inline int sr_avif_normalize_loop_count(int image_count, int repetition_count)
{
    if (image_count <= 1)
        return 1;
    if (repetition_count < 0)
        return 0; // AVIF_REPETITION_COUNT_INFINITE (-1) or UNKNOWN (-2) -> infinite
    if (repetition_count >= INT_MAX)
        return INT_MAX;
    return repetition_count + 1;
}

static inline void sr_avif_configure_decoder(avifDecoder* dec, bool for_probe = false)
{
    dec->maxThreads = 1;
    dec->strictFlags = AVIF_STRICT_DISABLED;
    if (for_probe)
    {
        dec->imageDimensionLimit = 0;
        dec->imageSizeLimit = AVIF_DEFAULT_IMAGE_SIZE_LIMIT;
        return;
    }
    dec->imageDimensionLimit = static_cast<uint32_t>(SR_MAX_DECODE_DIM);
    uint64_t max_pixels = sr_get_max_decode_pixels();
    if (max_pixels == 0 || max_pixels > static_cast<uint64_t>(AVIF_DEFAULT_IMAGE_SIZE_LIMIT))
        dec->imageSizeLimit = AVIF_DEFAULT_IMAGE_SIZE_LIMIT;
    else
        dec->imageSizeLimit = static_cast<uint32_t>(max_pixels);
}

static inline bool probe_avif(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    bool is_strict_brand = false;
    if (!sr_is_avif_candidate(data, size, is_strict_brand))
        return false;

    avifDecoder* dec = avifDecoderCreate();
    if (!dec)
    {
        if (is_strict_brand)
        {
            matched_sig = true;
            out.err = "failed to create avif decoder";
            out.errorCode = "oom";
        }
        return false;
    }

    sr_avif_configure_decoder(dec, true);

    avifResult res = avifDecoderSetIOMemory(dec, data, size);
    if (res == AVIF_RESULT_OK)
        res = avifDecoderParse(dec);

    if (res != AVIF_RESULT_OK || !dec->image || dec->image->width == 0 || dec->image->height == 0)
    {
        if (is_strict_brand)
        {
            matched_sig = true;
            out.err = (res != AVIF_RESULT_OK) ? avifResultToString(res) : "invalid avif header";
            out.errorCode = "io_error";
        }
        avifDecoderDestroy(dec);
        return false;
    }

    matched_sig = true;

    avifCropRect cropRect;
    sr_avif_compute_crop_rect(dec->image, cropRect);
    int orientation = sr_avif_compute_orientation(dec->image);

    bool is_anim = (dec->imageCount > 1);
    out.format = "avif";
    out.origWidth = static_cast<int>(cropRect.width);
    out.origHeight = static_cast<int>(cropRect.height);
    out.isAnimated = is_anim;
    out.frameCount = (dec->imageCount > 0) ? dec->imageCount : 1;
    out.hasAlpha = (dec->alphaPresent != AVIF_FALSE);
    out.bitDepth = (dec->image->depth > 0) ? static_cast<int>(dec->image->depth) : 8;
    out.loopCount = sr_avif_normalize_loop_count(dec->imageCount, dec->repetitionCount);
    out.orientation = orientation;

    avifDecoderDestroy(dec);
    return true;
}

static inline bool sr_avif_is_oom_result(avifResult res, const avifDecoder* dec)
{
    if (res == AVIF_RESULT_OUT_OF_MEMORY)
        return true;
    if (dec && dec->diag.error[0] != '\0')
    {
        if (std::strstr(dec->diag.error, "limit") != nullptr ||
            std::strstr(dec->diag.error, "Limit") != nullptr ||
            std::strstr(dec->diag.error, "too large") != nullptr)
        {
            return true;
        }
    }
    return false;
}

static inline bool load_avif(Task& v)
{
    if (!v.fileDate || v.fileSize < 12)
        return false;

    const uint8_t* raw_data = static_cast<const uint8_t*>(v.fileDate);
    const size_t raw_size = static_cast<size_t>(v.fileSize);
    bool is_strict_brand = false;
    if (!sr_is_avif_candidate(raw_data, raw_size, is_strict_brand))
        return false;

    avifDecoder* dec = avifDecoderCreate();
    if (!dec)
    {
        if (is_strict_brand)
        {
            v.err = "failed to create avif decoder";
            v.err_code = "oom";
        }
        return false;
    }

    sr_avif_configure_decoder(dec);

    avifResult res = avifDecoderSetIOMemory(dec, raw_data, raw_size);
    if (res == AVIF_RESULT_OK)
        res = avifDecoderParse(dec);

    if (res != AVIF_RESULT_OK || !dec->image || dec->image->width == 0 || dec->image->height == 0)
    {
        if (is_strict_brand)
        {
            v.err = (res != AVIF_RESULT_OK) ? avifResultToString(res) : "failed to parse avif";
            v.err_code = sr_avif_is_oom_result(res, dec) ? "oom" : "io_error";
        }
        avifDecoderDestroy(dec);
        return false;
    }

    if (!sr_check_decode_dims(dec->image->width, dec->image->height, v.err, v.err_code))
    {
        avifDecoderDestroy(dec);
        return false;
    }

    const int decode_threads = sr_calc_decode_threads(dec->image->width, dec->image->height, SrDecodeCodec::AVIF);
    dec->maxThreads = decode_threads;

    const bool has_alpha = (dec->alphaPresent != AVIF_FALSE);
    const int channels = has_alpha ? 4 : 3;
    const int src_depth = (dec->image->depth > 0) ? static_cast<int>(dec->image->depth) : 8;
    const bool is16 = (src_depth > 8);
    const size_t bytes_per_sample = is16 ? 2u : 1u;
    const size_t bytes_per_pixel = static_cast<size_t>(channels) * bytes_per_sample;
    const int total_frames = (dec->imageCount > 0) ? dec->imageCount : 1;

    if (!v.first_frame_only)
    {
        uint64_t frame_bytes = static_cast<uint64_t>(dec->image->width) *
                               static_cast<uint64_t>(dec->image->height) *
                               static_cast<uint64_t>(bytes_per_pixel);
        if (static_cast<uint64_t>(total_frames) > SR_MAX_BATCH_DECODE_FRAMES ||
            frame_bytes > SR_MAX_BATCH_DECODE_BYTES ||
            static_cast<uint64_t>(total_frames) > SR_MAX_BATCH_DECODE_BYTES / std::max<uint64_t>(1ULL, frame_bytes))
        {
            v.err = "animated avif decoded frames exceed memory limit";
            v.err_code = "oom";
            avifDecoderDestroy(dec);
            return false;
        }
    }

    std::vector<uint8_t> decoded_icc;
    if (dec->image->icc.data && sr_is_valid_rgb_icc(dec->image->icc.data, dec->image->icc.size))
    {
        decoded_icc.assign(dec->image->icc.data, dec->image->icc.data + dec->image->icc.size);
    }

    const int orientation = v.auto_transfom ? sr_avif_compute_orientation(dec->image) : 1;
    v.isAnimated = (total_frames > 1);
    v.loop_count = sr_avif_normalize_loop_count(total_frames, dec->repetitionCount);

    std::vector<uint8_t> full_rgb_buf;
    bool ok = true;

    while (true)
    {
        res = avifDecoderNextImage(dec);
        if (res == AVIF_RESULT_NO_IMAGES_REMAINING)
            break;
        if (res != AVIF_RESULT_OK)
        {
            v.err = avifResultToString(res);
            v.err_code = sr_avif_is_oom_result(res, dec) ? "oom" : "io_error";
            ok = false;
            break;
        }

        const avifImage* img = dec->image;
        if (!sr_check_decode_dims(img->width, img->height, v.err, v.err_code))
        {
            ok = false;
            break;
        }

        avifCropRect cropRect;
        sr_avif_compute_crop_rect(img, cropRect);
        const int crop_w = static_cast<int>(cropRect.width);
        const int crop_h = static_cast<int>(cropRect.height);
        const bool no_crop = (cropRect.x == 0 && cropRect.y == 0 &&
                              cropRect.width == img->width && cropRect.height == img->height);

        const size_t full_row_bytes = static_cast<size_t>(img->width) * bytes_per_pixel;
        if (static_cast<size_t>(img->height) > SIZE_MAX / full_row_bytes)
        {
            v.err = "avif frame size overflow";
            v.err_code = "oom";
            ok = false;
            break;
        }
        const size_t full_bytes = full_row_bytes * static_cast<size_t>(img->height);

        ncnn::Mat* frame_mat = new ncnn::Mat();
        frame_mat->create(crop_w, crop_h, bytes_per_pixel, channels);
        if (frame_mat->empty())
        {
            delete frame_mat;
            v.err = "out of memory allocating avif frame";
            v.err_code = "oom";
            ok = false;
            break;
        }

        avifRGBImage rgb;
        avifRGBImageSetDefaults(&rgb, img);
        rgb.format = has_alpha ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_RGB;
        // CRITICAL: For 10/12-bit AVIF, force depth=16 so uint16_t is full-range 0..65535.
        rgb.depth = is16 ? 16u : 8u;
        rgb.alphaPremultiplied = AVIF_FALSE;
        const uint64_t img_pixels = static_cast<uint64_t>(img->width) * static_cast<uint64_t>(img->height);
        rgb.maxThreads = (img_pixels >= 2000000ULL) ? std::min(2, decode_threads) : 1;
        rgb.rowBytes = static_cast<uint32_t>(full_row_bytes);

        if (no_crop)
        {
            // Zero-copy directly into frame_mat->data
            rgb.pixels = static_cast<uint8_t*>(frame_mat->data);
            res = avifImageYUVToRGB(img, &rgb);
            if (res != AVIF_RESULT_OK)
            {
                delete frame_mat;
                v.err = avifResultToString(res);
                v.err_code = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
                ok = false;
                break;
            }
        }
        else
        {
            full_rgb_buf.resize(full_bytes);
            rgb.pixels = full_rgb_buf.data();
            res = avifImageYUVToRGB(img, &rgb);
            if (res != AVIF_RESULT_OK)
            {
                delete frame_mat;
                v.err = avifResultToString(res);
                v.err_code = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
                ok = false;
                break;
            }

            const size_t crop_row_bytes = static_cast<size_t>(crop_w) * bytes_per_pixel;
            const uint8_t* src_base = full_rgb_buf.data() +
                static_cast<size_t>(cropRect.y) * full_row_bytes +
                static_cast<size_t>(cropRect.x) * bytes_per_pixel;
            uint8_t* dst_base = static_cast<uint8_t*>(frame_mat->data);
            for (int y = 0; y < crop_h; ++y)
            {
                std::memcpy(dst_base + static_cast<size_t>(y) * crop_row_bytes,
                            src_base + static_cast<size_t>(y) * full_row_bytes,
                            crop_row_bytes);
            }
        }

        // Step 2: Apply irot -> imir (or EXIF fallback) when autoTransform is enabled
        if (orientation != 1)
        {
            int out_w = frame_mat->w;
            int out_h = frame_mat->h;
            uint8_t* rotated = apply_orientation(static_cast<const uint8_t*>(frame_mat->data), out_w, out_h, static_cast<int>(bytes_per_pixel), orientation);
            if (rotated != nullptr)
            {
                ncnn::Mat* rotated_mat = new ncnn::Mat();
                rotated_mat->create(out_w, out_h, bytes_per_pixel, channels);
                if (rotated_mat->empty())
                {
                    free(rotated);
                    delete rotated_mat;
                    delete frame_mat;
                    v.err = "out of memory rotating avif frame";
                    v.err_code = "oom";
                    ok = false;
                    break;
                }
                std::memcpy(rotated_mat->data, rotated,
                            static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * bytes_per_pixel);
                free(rotated);
                delete frame_mat;
                frame_mat = rotated_mat;
            }
        }

        int duration_ms = 100;
        if (total_frames > 1)
        {
            duration_ms = sr_safe_duration_ms(dec->imageTiming.duration * 1000.0);
        }

        v.inImage.push_back(frame_mat);
        v.inFrame.push_back(duration_ms);

        if (v.first_frame_only)
            break;
    }

    avifDecoderDestroy(dec);

    if (!ok || v.inImage.empty())
    {
        v.clear_in_image();
        v.inFrame.clear();
        return false;
    }

    v.iccProfile.swap(decoded_icc);
    v.inBitDepth = src_depth;
    v.bitDepth = is16 ? 16 : 8;
    v.load_format = "avif";
    if (v.save_format.empty())
    {
#ifdef SR_ENABLE_AVIF_ENCODE
        v.save_format = "avif";
#else
        v.save_format = "webp";
#endif
    }
    return true;
}

#ifdef SR_ENABLE_AVIF_ENCODE
static inline bool save_avif(Task& v)
{
    if (v.outImage.empty())
    {
        v.err = "empty outimage";
        return false;
    }

    ncnn::Mat* first_ptr = *v.outImage.begin();
    if (!first_ptr || first_ptr->empty() || first_ptr->w <= 0 || first_ptr->h <= 0 ||
        (first_ptr->elempack != 3 && first_ptr->elempack != 4))
    {
        v.err = "invalid outimage";
        return false;
    }

    const int width = first_ptr->w;
    const int height = first_ptr->h;
    const int channels = first_ptr->elempack;
    const bool is16 = sr_is_16bit_mat(*first_ptr);
    const size_t bytes_per_pixel = is16 ? (static_cast<size_t>(channels) * 2u) : static_cast<size_t>(channels);
    if (first_ptr->elemsize != bytes_per_pixel)
    {
        v.err = "invalid outimage";
        return false;
    }

    for (std::list<ncnn::Mat*>::iterator it = v.outImage.begin(); it != v.outImage.end(); ++it)
    {
        if (!*it || (*it)->empty() || (*it)->w != width || (*it)->h != height ||
            (*it)->elempack != channels || (*it)->elemsize != bytes_per_pixel)
        {
            v.err = "inconsistent avif frame dimensions";
            return false;
        }
    }

    const bool is_animation = (v.outImage.size() > 1);
    const int quality = std::max(1, std::min(100, v.avif_quality));
    const int speed = std::max(0, std::min(10, v.avif_speed));
    const bool lossless = (quality == 100);
    const uint32_t avif_depth = is16 ? 12u : 8u;
    const avifPixelFormat yuv_fmt = lossless ? AVIF_PIXEL_FORMAT_YUV444 : AVIF_PIXEL_FORMAT_YUV420;

    avifEncoder* enc = avifEncoderCreate();
    if (!enc)
    {
        v.err = "failed to create avif encoder";
        v.err_code = "oom";
        return false;
    }

    enc->maxThreads = sr_calc_encode_threads(
        static_cast<uint64_t>(width), static_cast<uint64_t>(height), v.outImage.size(), SrDecodeCodec::AVIF);
    enc->speed = speed;
    enc->quality = lossless ? AVIF_QUALITY_LOSSLESS : quality;
    enc->qualityAlpha = lossless ? AVIF_QUALITY_LOSSLESS : quality;
    enc->autoTiling = AVIF_TRUE;
    if (is_animation)
    {
        enc->timescale = 1000;
        enc->repetitionCount = (v.loop_count <= 0) ? AVIF_REPETITION_COUNT_INFINITE : (v.loop_count - 1);
    }

    avifRWData output = AVIF_DATA_EMPTY;
    bool ok = true;

    std::list<ncnn::Mat*>::iterator it = v.outImage.begin();
    std::list<int>::iterator dur_it = v.inFrame.begin();
    bool first_frame = true;

    for (; it != v.outImage.end(); ++it, first_frame = false)
    {
        ncnn::Mat& frame = **it;
        int duration_ms = 100;
        if (dur_it != v.inFrame.end())
        {
            duration_ms = (*dur_it > 0) ? *dur_it : 1;
            ++dur_it;
        }

        avifImage* img = avifImageCreate(static_cast<uint32_t>(width), static_cast<uint32_t>(height), avif_depth, yuv_fmt);
        if (!img)
        {
            v.err = "out of memory allocating avif image";
            v.err_code = "oom";
            ok = false;
            break;
        }

        img->yuvRange = AVIF_RANGE_FULL;
        bool has_valid_icc = false;
        if (first_frame && !v.iccProfile.empty() && sr_is_valid_rgb_icc(v.iccProfile.data(), v.iccProfile.size()))
        {
            if (avifImageSetProfileICC(img, v.iccProfile.data(), v.iccProfile.size()) == AVIF_RESULT_OK)
                has_valid_icc = true;
        }
        if (has_valid_icc)
        {
            img->colorPrimaries = AVIF_COLOR_PRIMARIES_UNSPECIFIED;
            img->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_UNSPECIFIED;
        }
        else
        {
            img->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;
            img->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
        }
        img->matrixCoefficients = lossless ? AVIF_MATRIX_COEFFICIENTS_IDENTITY : AVIF_MATRIX_COEFFICIENTS_BT601;

        avifRGBImage rgb;
        avifRGBImageSetDefaults(&rgb, img);
        rgb.format = (channels == 4) ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_RGB;
        // Input Mat is 16-bit full-range 0..65535 when is16; libavif scales cleanly to 12-bit YUV.
        rgb.depth = is16 ? 16u : 8u;
        rgb.alphaPremultiplied = AVIF_FALSE;
        rgb.maxThreads = 1;
        if (!lossless && yuv_fmt == AVIF_PIXEL_FORMAT_YUV420)
            rgb.chromaDownsampling = AVIF_CHROMA_DOWNSAMPLING_SHARP_YUV;
        rgb.pixels = static_cast<uint8_t*>(frame.data);
        rgb.rowBytes = static_cast<uint32_t>(static_cast<size_t>(width) * bytes_per_pixel);

        avifResult res = avifImageRGBToYUV(img, &rgb);
        if (res == AVIF_RESULT_NOT_IMPLEMENTED && rgb.chromaDownsampling == AVIF_CHROMA_DOWNSAMPLING_SHARP_YUV)
        {
            rgb.chromaDownsampling = AVIF_CHROMA_DOWNSAMPLING_AUTOMATIC;
            res = avifImageRGBToYUV(img, &rgb);
        }
        if (res != AVIF_RESULT_OK)
        {
            v.err = avifResultToString(res);
            v.err_code = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
            avifImageDestroy(img);
            ok = false;
            break;
        }

        avifAddImageFlags flags = is_animation ? AVIF_ADD_IMAGE_FLAG_NONE : AVIF_ADD_IMAGE_FLAG_SINGLE;
        uint64_t duration_ts = is_animation ? static_cast<uint64_t>(duration_ms) : 1ULL;
        res = avifEncoderAddImage(enc, img, duration_ts, flags);
        avifImageDestroy(img);
        if (res != AVIF_RESULT_OK)
        {
            v.err = avifResultToString(res);
            v.err_code = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
            ok = false;
            break;
        }
    }

    if (ok)
    {
        avifResult res = avifEncoderFinish(enc, &output);
        if (res != AVIF_RESULT_OK || !output.data || output.size == 0 || output.size > static_cast<size_t>(INT_MAX))
        {
            v.err = (res != AVIF_RESULT_OK) ? avifResultToString(res) : "empty avif encoded output";
            v.err_code = (res == AVIF_RESULT_OUT_OF_MEMORY) ? "oom" : "io_error";
            ok = false;
        }
    }

    avifEncoderDestroy(enc);

    if (!ok)
    {
        avifRWDataFree(&output);
        return false;
    }

    void* outBuf = malloc(output.size);
    if (!outBuf)
    {
        avifRWDataFree(&output);
        v.err = "out of memory copying avif output";
        v.err_code = "oom";
        return false;
    }
    std::memcpy(outBuf, output.data, output.size);
    v.out = outBuf;
    v.outSize = static_cast<int>(output.size);
    v.allOutSize = static_cast<int>(output.size);
    v.bitDepth = is16 ? 12 : 8;
    avifRWDataFree(&output);
    return true;
}
#endif // SR_ENABLE_AVIF_ENCODE

#endif // AVIF_IMAGE_H
