#ifndef JXL_IMAGE_H
#define JXL_IMAGE_H

#ifndef JXL_STATIC_DEFINE
#define JXL_STATIC_DEFINE
#endif
#ifndef JXL_CMS_STATIC_DEFINE
#define JXL_CMS_STATIC_DEFINE
#endif
#ifndef JXL_THREADS_STATIC_DEFINE
#define JXL_THREADS_STATIC_DEFINE
#endif
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <climits>
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <jxl/cms.h>
#include <jxl/thread_parallel_runner.h>

struct SrJxlRunnerGuard
{
    void* runner = nullptr;
    SrJxlRunnerGuard() = default;
    ~SrJxlRunnerGuard()
    {
        if (runner)
        {
            JxlThreadParallelRunnerDestroy(runner);
            runner = nullptr;
        }
    }
    SrJxlRunnerGuard(const SrJxlRunnerGuard&) = delete;
    SrJxlRunnerGuard& operator=(const SrJxlRunnerGuard&) = delete;
};

bool load_jxl(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* raw_data = static_cast<const uint8_t*>(v.fileDate);
    size_t raw_size = static_cast<size_t>(v.fileSize);
    JxlSignature sig = JxlSignatureCheck(raw_data, raw_size);
    if (sig != JXL_SIG_CODESTREAM && sig != JXL_SIG_CONTAINER)
        return false;

    JxlDecoder* dec = JxlDecoderCreate(NULL);
    if (!dec)
        return false;

    const JxlCmsInterface* cms = JxlGetDefaultCms();
    if (cms)
        JxlDecoderSetCms(dec, *cms);

    const int events = JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING | JXL_DEC_FRAME | JXL_DEC_FULL_IMAGE;
    if (JxlDecoderSubscribeEvents(dec, events) != JXL_DEC_SUCCESS)
    {
        JxlDecoderDestroy(dec);
        return false;
    }

    if (JxlDecoderSetKeepOrientation(dec, v.auto_transfom ? JXL_FALSE : JXL_TRUE) != JXL_DEC_SUCCESS)
    {
        JxlDecoderDestroy(dec);
        return false;
    }

    JxlDecoderSetUnpremultiplyAlpha(dec, JXL_TRUE);

    if (JxlDecoderSetInput(dec, raw_data, raw_size) != JXL_DEC_SUCCESS)
    {
        JxlDecoderDestroy(dec);
        return false;
    }
    JxlDecoderCloseInput(dec);

    JxlPixelFormat format = {
        3,
        JXL_TYPE_UINT8,
        JXL_NATIVE_ENDIAN,
        0
    };
    JxlBasicInfo info;
    std::memset(&info, 0, sizeof(info));
    JxlFrameHeader frame_header;
    size_t frame_buffer_size = 0;
    size_t channels = 3;
    size_t bytes_per_sample = 1;
    bool is16 = false;
    int duration_ms = 100;
    bool has_basic_info = false;
    bool is_animation = false;
    bool is_first_frame_last = false;
    int src_bit_depth = 8;
    int jxl_loop_count = 1;
    uint64_t total_decoded_bytes = 0;
    ncnn::Mat* current_frame = NULL;
    std::vector<uint8_t> decoded_icc;
    SrJxlRunnerGuard runner_guard;
    bool runner_bound = false;
    bool success = false;

    for (;;)
    {
        JxlDecoderStatus status = JxlDecoderProcessInput(dec);
        if (status == JXL_DEC_ERROR)
        {
            break;
        }
        else if (status == JXL_DEC_NEED_MORE_INPUT)
        {
            v.err = "jxl decode data fail!";
            break;
        }
        else if (status == JXL_DEC_BASIC_INFO)
        {
            if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS)
                break;

            if (!sr_check_decode_dims(info.xsize, info.ysize, v.err, v.err_code))
                break;

            if (!runner_bound)
            {
                const int jxl_threads = sr_calc_decode_threads(info.xsize, info.ysize, SrDecodeCodec::JXL);
                if (jxl_threads > 1)
                {
                    runner_bound = true;
                    runner_guard.runner = JxlThreadParallelRunnerCreate(NULL, static_cast<size_t>(jxl_threads));
                    if (runner_guard.runner)
                    {
                        JxlDecoderRewind(dec);
                        if (JxlDecoderSetParallelRunner(dec, JxlThreadParallelRunner, runner_guard.runner) != JXL_DEC_SUCCESS ||
                            JxlDecoderSetInput(dec, raw_data, raw_size) != JXL_DEC_SUCCESS)
                        {
                            break;
                        }
                        JxlDecoderCloseInput(dec);
                        continue;
                    }
                }
            }

            is_animation = (info.have_animation == JXL_TRUE);
            jxl_loop_count = is_animation ? sr_clamp_u32_to_int(info.animation.num_loops) : 1;
            channels = (info.alpha_bits > 0) ? 4 : 3;
            src_bit_depth = (info.bits_per_sample > 0) ? static_cast<int>(info.bits_per_sample) : 8;
            is16 = (info.bits_per_sample > 8);
            bytes_per_sample = is16 ? 2u : 1u;
            format.num_channels = static_cast<uint32_t>(channels);
            format.data_type = is16 ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8;

            if (JxlDecoderImageOutBufferSize(dec, &format, &frame_buffer_size) != JXL_DEC_SUCCESS)
                break;

            size_t expected_size = static_cast<size_t>(info.xsize) * static_cast<size_t>(info.ysize) * channels * bytes_per_sample;
            if (frame_buffer_size == 0 || frame_buffer_size > expected_size)
                break;

            has_basic_info = true;
        }
        else if (status == JXL_DEC_COLOR_ENCODING)
        {
            if (has_basic_info && info.num_color_channels == 3)
            {
                bool is_plain_srgb = false;
                JxlColorEncoding ce;
                if (JxlDecoderGetColorAsEncodedProfile(dec, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &ce) == JXL_DEC_SUCCESS)
                {
                    if (ce.color_space == JXL_COLOR_SPACE_RGB &&
                        ce.white_point == JXL_WHITE_POINT_D65 &&
                        ce.primaries == JXL_PRIMARIES_SRGB &&
                        ce.transfer_function == JXL_TRANSFER_FUNCTION_SRGB)
                    {
                        is_plain_srgb = true;
                    }
                }
                if (!is_plain_srgb)
                {
                    size_t icc_size = 0;
                    if (JxlDecoderGetICCProfileSize(dec, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &icc_size) == JXL_DEC_SUCCESS &&
                        icc_size >= 128 && icc_size <= 16u * 1024u * 1024u)
                    {
                        std::vector<uint8_t> icc(icc_size);
                        if (JxlDecoderGetColorAsICCProfile(dec, JXL_COLOR_PROFILE_TARGET_ORIGINAL, icc.data(), icc_size) == JXL_DEC_SUCCESS &&
                            sr_is_valid_rgb_icc(icc.data(), icc.size()))
                        {
                            if (info.uses_original_profile == JXL_TRUE ||
                                JxlDecoderSetOutputColorProfile(dec, NULL, icc.data(), icc.size()) == JXL_DEC_SUCCESS)
                            {
                                decoded_icc.swap(icc);
                            }
                        }
                    }
                }
            }
        }
        else if (status == JXL_DEC_FRAME)
        {
            if (!has_basic_info)
                break;

            if (is_animation)
            {
                if (JxlDecoderGetFrameHeader(dec, &frame_header) == JXL_DEC_SUCCESS)
                {
                    if (v.inImage.empty() && frame_header.is_last == JXL_TRUE)
                        is_first_frame_last = true;
                    if (info.animation.tps_numerator > 0)
                    {
                        double ms = static_cast<double>(frame_header.duration) * 1000.0 *
                            static_cast<double>(info.animation.tps_denominator) /
                            static_cast<double>(info.animation.tps_numerator);
                        duration_ms = sr_safe_duration_ms(ms);
                    }
                    else
                    {
                        duration_ms = 100;
                    }
                }
                else
                {
                    duration_ms = 100;
                }
            }
            else
            {
                duration_ms = 100;
            }

            if (!v.first_frame_only)
            {
                uint64_t frame_sz = static_cast<uint64_t>(info.xsize) * static_cast<uint64_t>(info.ysize) *
                                    static_cast<uint64_t>(channels) * static_cast<uint64_t>(bytes_per_sample);
                if (v.inImage.size() >= SR_MAX_BATCH_DECODE_FRAMES ||
                    frame_sz > SR_MAX_BATCH_DECODE_BYTES ||
                    total_decoded_bytes > SR_MAX_BATCH_DECODE_BYTES - frame_sz)
                {
                    v.err = "animated jxl decoded frames exceed memory limit";
                    v.err_code = "oom";
                    break;
                }
                total_decoded_bytes += frame_sz;
            }

            if (current_frame)
            {
                delete current_frame;
                current_frame = NULL;
            }

            current_frame = new ncnn::Mat();
            current_frame->create(static_cast<int>(info.xsize), static_cast<int>(info.ysize), channels * bytes_per_sample, static_cast<int>(channels));
            if (current_frame->empty())
            {
                delete current_frame;
                current_frame = NULL;
                v.err = "out of memory allocating jxl frame";
                v.err_code = "oom";
                break;
            }
        }
        else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
        {
            if (!current_frame || current_frame->empty())
                break;

            if (JxlDecoderSetImageOutBuffer(dec, &format, current_frame->data, frame_buffer_size) != JXL_DEC_SUCCESS)
                break;
        }
        else if (status == JXL_DEC_FULL_IMAGE)
        {
            if (current_frame)
            {
                v.inImage.push_back(current_frame);
                v.inFrame.push_back(duration_ms);
                current_frame = NULL;
                if (v.first_frame_only)
                {
                    success = true;
                    break;
                }
            }
        }
        else if (status == JXL_DEC_SUCCESS)
        {
            success = true;
            break;
        }
    }

    if (current_frame)
    {
        delete current_frame;
        current_frame = NULL;
    }
    JxlDecoderDestroy(dec);

    if (success && !v.inImage.empty())
    {
        v.iccProfile.swap(decoded_icc);
        v.bitDepth = is16 ? 16 : 8;
        v.inBitDepth = src_bit_depth;
        bool multi_frame = is_animation && !is_first_frame_last;
        v.isAnimated = multi_frame || (v.inImage.size() > 1);
        v.loop_count = v.isAnimated ? jxl_loop_count : 1;
        if (v.save_format.length() == 0) v.save_format = "jxl";
        v.load_format = "jxl";
        return true;
    }

    v.clear_in_image();
    v.inFrame.clear();
    return false;
}

bool jxl_save(Task& v)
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
    const size_t channels = static_cast<size_t>(first_ptr->elempack);
    const bool is16 = sr_is_16bit_mat(*first_ptr);
    const size_t bytes_per_pixel = is16 ? (channels * 2u) : channels;
    if (first_ptr->elemsize != bytes_per_pixel)
    {
        v.err = "invalid outimage";
        return false;
    }

    for (std::list<ncnn::Mat*>::iterator it = v.outImage.begin(); it != v.outImage.end(); ++it)
    {
        if (!*it || (*it)->empty() || (*it)->w != width || (*it)->h != height ||
            static_cast<size_t>((*it)->elempack) != channels || (*it)->elemsize != bytes_per_pixel)
        {
            v.err = "inconsistent jxl frame dimensions";
            return false;
        }
    }

    bool is_animation = (v.outImage.size() > 1);
    SrJxlRunnerGuard runner_guard;
    JxlEncoder* enc = JxlEncoderCreate(NULL);
    if (!enc)
        return false;

    const int enc_threads = sr_calc_encode_threads(
        static_cast<uint64_t>(width), static_cast<uint64_t>(height), v.outImage.size(), SrDecodeCodec::JXL);
    if (enc_threads > 1)
    {
        runner_guard.runner = JxlThreadParallelRunnerCreate(NULL, static_cast<size_t>(enc_threads));
        if (runner_guard.runner)
        {
            if (JxlEncoderSetParallelRunner(enc, JxlThreadParallelRunner, runner_guard.runner) != JXL_ENC_SUCCESS)
            {
                JxlThreadParallelRunnerDestroy(runner_guard.runner);
                runner_guard.runner = nullptr;
            }
        }
    }

    const JxlCmsInterface* cms = JxlGetDefaultCms();
    if (cms)
        JxlEncoderSetCms(enc, *cms);

    const bool jxl_lossless = (v.jxl_quality == 100);
    const float distance = jxl_lossless
        ? 0.0f
        : ((v.jxl_quality >= 1 && v.jxl_quality <= 99)
            ? JxlEncoderDistanceFromQuality(static_cast<float>(v.jxl_quality))
            : 1.0f);
    const int effort = 7;

    JxlBasicInfo basic_info;
    JxlEncoderInitBasicInfo(&basic_info);
    basic_info.xsize = static_cast<uint32_t>(width);
    basic_info.ysize = static_cast<uint32_t>(height);
    basic_info.bits_per_sample = is16 ? 16u : 8u;
    basic_info.uses_original_profile = jxl_lossless ? JXL_TRUE : JXL_FALSE;
    basic_info.num_color_channels = 3;
    basic_info.alpha_bits = (channels == 4) ? (is16 ? 16u : 8u) : 0u;
    basic_info.num_extra_channels = (channels == 4) ? 1 : 0;
    if (is_animation)
    {
        basic_info.have_animation = JXL_TRUE;
        basic_info.animation.tps_numerator = 1000;
        basic_info.animation.tps_denominator = 1;
        basic_info.animation.num_loops = (v.loop_count >= 0) ? static_cast<uint32_t>(v.loop_count) : 0u;
        basic_info.animation.have_timecodes = JXL_FALSE;
    }
    else
    {
        basic_info.have_animation = JXL_FALSE;
    }

    if (JxlEncoderSetBasicInfo(enc, &basic_info) != JXL_ENC_SUCCESS)
    {
        v.err = "jxl set BasicInfo error!";
        JxlEncoderDestroy(enc);
        return false;
    }

    bool icc_set = false;
    if (!v.iccProfile.empty() && sr_is_valid_rgb_icc(v.iccProfile.data(), v.iccProfile.size()))
    {
        if (JxlEncoderSetICCProfile(enc, v.iccProfile.data(), v.iccProfile.size()) == JXL_ENC_SUCCESS)
            icc_set = true;
    }
    if (!icc_set)
    {
        JxlColorEncoding color_encoding;
        JxlColorEncodingSetToSRGB(&color_encoding, JXL_FALSE);
        if (JxlEncoderSetColorEncoding(enc, &color_encoding) != JXL_ENC_SUCCESS)
        {
            v.err = "jxl set ColorEncoding error!";
            JxlEncoderDestroy(enc);
            return false;
        }
    }

    JxlEncoderFrameSettings* frame_settings = JxlEncoderFrameSettingsCreate(enc, NULL);
    if (!frame_settings)
    {
        v.err = "jxl create frame settings error!";
        JxlEncoderDestroy(enc);
        return false;
    }

    if (jxl_lossless)
    {
        JxlEncoderSetFrameLossless(frame_settings, JXL_TRUE);
    }
    else
    {
        JxlEncoderSetFrameDistance(frame_settings, distance);
        JxlEncoderSetFrameLossless(frame_settings, JXL_FALSE);
    }
    JxlEncoderFrameSettingsSetOption(frame_settings, JXL_ENC_FRAME_SETTING_EFFORT, effort);
    if (jxl_lossless)
    {
        JxlEncoderFrameSettingsSetOption(frame_settings, JXL_ENC_FRAME_SETTING_RESAMPLING, 1);
    }

    JxlPixelFormat pixel_format = {
        static_cast<uint32_t>(channels),
        is16 ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8,
        JXL_NATIVE_ENDIAN,
        0
    };
    const size_t frame_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * bytes_per_pixel;

    std::list<ncnn::Mat*>::iterator i = v.outImage.begin();
    std::list<int>::iterator j = v.inFrame.begin();
    for (; i != v.outImage.end(); ++i)
    {
        ncnn::Mat& inimage = **i;
        int duration_ms = 100;
        if (j != v.inFrame.end())
        {
            duration_ms = (*j > 0) ? *j : 0;
            ++j;
        }

        if (is_animation)
        {
            JxlFrameHeader frame_header;
            JxlEncoderInitFrameHeader(&frame_header);
            frame_header.duration = static_cast<uint32_t>(duration_ms);
            if (JxlEncoderSetFrameHeader(frame_settings, &frame_header) != JXL_ENC_SUCCESS)
            {
                v.err = "jxl set frame header error!";
                JxlEncoderDestroy(enc);
                return false;
            }
        }

        if (JxlEncoderAddImageFrame(frame_settings, &pixel_format, inimage.data, frame_bytes) != JXL_ENC_SUCCESS)
        {
            v.err = "jxl encode frame error!";
            JxlEncoderDestroy(enc);
            return false;
        }
    }

    JxlEncoderCloseInput(enc);

    size_t out_cap = 128 * 1024;
    uint8_t* out_buf = static_cast<uint8_t*>(malloc(out_cap));
    if (!out_buf)
    {
        v.err = "jxl alloc output buffer error";
        JxlEncoderDestroy(enc);
        return false;
    }

    uint8_t* next_out = out_buf;
    size_t avail_out = out_cap;
    size_t out_size = 0;
    bool success = false;

    for (;;)
    {
        JxlEncoderStatus status = JxlEncoderProcessOutput(enc, &next_out, &avail_out);
        if (status == JXL_ENC_SUCCESS)
        {
            out_size = static_cast<size_t>(next_out - out_buf);
            if (out_size == 0 || out_size > static_cast<size_t>(INT_MAX))
            {
                v.err = "jxl invalid output size";
                break;
            }
            uint8_t* shrunk = static_cast<uint8_t*>(realloc(out_buf, out_size));
            if (shrunk)
            {
                out_buf = shrunk;
                out_cap = out_size;
            }
            success = true;
            break;
        }
        else if (status == JXL_ENC_NEED_MORE_OUTPUT)
        {
            size_t bytes_written = static_cast<size_t>(next_out - out_buf);
            if (out_cap >= static_cast<size_t>(INT_MAX))
            {
                v.err = "jxl output buffer too large";
                break;
            }
            size_t new_cap = (out_cap > static_cast<size_t>(INT_MAX) / 2) ? static_cast<size_t>(INT_MAX) : (out_cap * 2);
            uint8_t* new_buf = static_cast<uint8_t*>(realloc(out_buf, new_cap));
            if (!new_buf)
            {
                v.err = "jxl realloc output buffer error";
                break;
            }
            out_buf = new_buf;
            out_cap = new_cap;
            next_out = out_buf + bytes_written;
            avail_out = out_cap - bytes_written;
        }
        else
        {
            v.err = "jxl ProcessOutput error";
            break;
        }
    }

    JxlEncoderDestroy(enc);

    if (!success)
    {
        free(out_buf);
        v.out = NULL;
        v.outSize = 0;
        v.allOutSize = 0;
        return false;
    }

    v.out = out_buf;
    v.outSize = static_cast<int>(out_size);
    v.allOutSize = static_cast<int>(out_cap);
    return true;
}

#endif // JXL_IMAGE_H
