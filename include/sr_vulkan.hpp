/*
 * sr-vulkan Header-Only C++11 RAII SDK (ABI-safe wrapper over sr_vulkan_c.h)
 *
 * Safe to use across compiler versions, C++ standards (C++11..C++23), and
 * Windows CRT configurations because all cross-boundary calls traverse the
 * pure C ABI in sr_vulkan_c.h.
 */
#ifndef SR_VULKAN_HPP
#define SR_VULKAN_HPP

#include "sr_vulkan_c.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace sr {

namespace detail {

inline std::string query_c_string(size_t (*fn)(char*, size_t))
{
    size_t len = fn(nullptr, 0);
    if (len == 0)
        return std::string();
    std::string s(len, '\0');
    fn(&s[0], len + 1);
    return s;
}

inline std::string query_c_string_by_id(size_t (*fn)(int32_t, char*, size_t), int32_t id)
{
    size_t len = fn(id, nullptr, 0);
    if (len == 0)
        return std::string();
    std::string s(len, '\0');
    fn(id, &s[0], len + 1);
    return s;
}

} // namespace detail

class TaskResult {
public:
    TaskResult() { std::memset(&raw_, 0, sizeof(raw_)); }
    ~TaskResult() { reset(); }

    TaskResult(const TaskResult&) = delete;
    TaskResult& operator=(const TaskResult&) = delete;

    TaskResult(TaskResult&& other) noexcept : raw_(other.raw_)
    {
        std::memset(&other.raw_, 0, sizeof(other.raw_));
    }

    TaskResult& operator=(TaskResult&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            raw_ = other.raw_;
            std::memset(&other.raw_, 0, sizeof(other.raw_));
        }
        return *this;
    }

    void reset() { sr_c_task_result_free(&raw_); }

    sr_task_result_t* raw_mut() { reset(); return &raw_; }
    const sr_task_result_t& raw() const { return raw_; }

    bool ok() const { return raw_.is_success != 0; }
    const uint8_t* data() const { return raw_.data; }
    size_t size() const { return raw_.data_size; }
    std::string format() const { return raw_.format; }
    std::string in_format() const { return raw_.in_format; }
    int32_t in_width() const { return raw_.in_width; }
    int32_t in_height() const { return raw_.in_height; }
    int32_t out_width() const { return raw_.out_width; }
    int32_t out_height() const { return raw_.out_height; }
    int32_t bit_depth() const { return raw_.bit_depth; }
    int32_t channels() const { return raw_.channels; }
    int32_t model_index() const { return raw_.model_index; }
    int32_t requested_model_index() const { return raw_.requested_model_index; }
    bool is_animated() const { return raw_.is_animated != 0; }
    int32_t back_id() const { return raw_.back_id; }
    double tick() const { return raw_.tick; }
    double decode_tick() const { return raw_.decode_tick; }
    double proc_tick() const { return raw_.proc_tick; }
    double encode_tick() const { return raw_.encode_tick; }
    std::string error_code() const { return raw_.error_code; }
    std::string error_message() const { return raw_.error_message ? raw_.error_message : ""; }

private:
    sr_task_result_t raw_;
};

class DecodeRawResult {
public:
    DecodeRawResult() { std::memset(&raw_, 0, sizeof(raw_)); }
    ~DecodeRawResult() { reset(); }

    DecodeRawResult(const DecodeRawResult&) = delete;
    DecodeRawResult& operator=(const DecodeRawResult&) = delete;

    DecodeRawResult(DecodeRawResult&& other) noexcept : raw_(other.raw_)
    {
        std::memset(&other.raw_, 0, sizeof(other.raw_));
    }

    DecodeRawResult& operator=(DecodeRawResult&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            raw_ = other.raw_;
            std::memset(&other.raw_, 0, sizeof(other.raw_));
        }
        return *this;
    }

    void reset() { sr_c_decode_raw_result_free(&raw_); }

    sr_decode_raw_result_t* raw_mut() { reset(); return &raw_; }
    const sr_decode_raw_result_t& raw() const { return raw_; }

    bool ok() const { return raw_.is_success != 0; }
    const uint8_t* data() const { return raw_.data; }
    size_t size() const { return raw_.data_size; }
    int32_t width() const { return raw_.width; }
    int32_t height() const { return raw_.height; }
    int32_t channels() const { return raw_.channels; }
    std::string pixel_format() const { return raw_.pixel_format; }
    int32_t orig_width() const { return raw_.orig_width; }
    int32_t orig_height() const { return raw_.orig_height; }
    int32_t bit_depth() const { return raw_.bit_depth; }
    int32_t out_bit_depth() const { return raw_.out_bit_depth; }
    bool has_alpha() const { return raw_.has_alpha != 0; }
    std::string format() const { return raw_.format; }
    bool is_animated() const { return raw_.is_animated != 0; }
    std::string error_code() const { return raw_.error_code; }
    std::string error_message() const { return raw_.error_message ? raw_.error_message : ""; }

private:
    sr_decode_raw_result_t raw_;
};

class ProbeResult {
public:
    ProbeResult() { std::memset(&raw_, 0, sizeof(raw_)); }
    ~ProbeResult() { reset(); }

    ProbeResult(const ProbeResult&) = delete;
    ProbeResult& operator=(const ProbeResult&) = delete;

    ProbeResult(ProbeResult&& other) noexcept : raw_(other.raw_)
    {
        std::memset(&other.raw_, 0, sizeof(other.raw_));
    }

    ProbeResult& operator=(ProbeResult&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            raw_ = other.raw_;
            std::memset(&other.raw_, 0, sizeof(other.raw_));
        }
        return *this;
    }

    void reset() { sr_c_probe_result_free(&raw_); }

    sr_probe_result_t* raw_mut() { reset(); return &raw_; }
    const sr_probe_result_t& raw() const { return raw_; }

    bool ok() const { return raw_.is_success != 0; }
    std::string format() const { return raw_.format; }
    int32_t width() const { return raw_.width; }
    int32_t height() const { return raw_.height; }
    int32_t orig_width() const { return raw_.orig_width; }
    int32_t orig_height() const { return raw_.orig_height; }
    bool is_animated() const { return raw_.is_animated != 0; }
    int32_t frame_count() const { return raw_.frame_count; }
    bool has_alpha() const { return raw_.has_alpha != 0; }
    int32_t bit_depth() const { return raw_.bit_depth; }
    int32_t loop_count() const { return raw_.loop_count; }
    int32_t orientation() const { return raw_.orientation; }
    bool has_dispose_prev() const { return raw_.has_dispose_prev != 0; }
    std::string error_code() const { return raw_.error_code; }
    std::string error_message() const { return raw_.error_message ? raw_.error_message : ""; }

private:
    sr_probe_result_t raw_;
};

struct ModelInfo {
    int32_t index = 0;
    int32_t tta_index = 0;
    std::string name;
    std::string model_dir;
    std::string file_name;
    sr_engine_t engine = SR_ENGINE_REALESRGAN;
    int32_t scale = 4;
    int32_t noise = -1;
    int32_t prepadding = -1;
    bool is_builtin = false;
    bool is_auto_route = false;
};

class AnimFrame {
public:
    AnimFrame() { std::memset(&raw_, 0, sizeof(raw_)); }
    ~AnimFrame() { reset(); }

    AnimFrame(const AnimFrame&) = delete;
    AnimFrame& operator=(const AnimFrame&) = delete;

    AnimFrame(AnimFrame&& other) noexcept : raw_(other.raw_)
    {
        std::memset(&other.raw_, 0, sizeof(other.raw_));
    }

    AnimFrame& operator=(AnimFrame&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            raw_ = other.raw_;
            std::memset(&other.raw_, 0, sizeof(other.raw_));
        }
        return *this;
    }

    void reset() { sr_c_anim_frame_free(&raw_); }

    sr_anim_frame_t* raw_mut() { reset(); return &raw_; }
    const sr_anim_frame_t& raw() const { return raw_; }

    sr_anim_frame_status_t status() const { return raw_.status; }
    bool is_ok() const { return raw_.status == SR_ANIM_FRAME_OK; }
    bool is_eof() const { return raw_.status == SR_ANIM_FRAME_EOF; }
    const uint8_t* pixels() const { return raw_.pixels; }
    size_t size() const { return raw_.pixels_size; }
    bool used_external_buf() const { return raw_.used_external_buf != 0; }
    int32_t width() const { return raw_.width; }
    int32_t height() const { return raw_.height; }
    int32_t channels() const { return raw_.channels; }
    std::string pixel_format() const { return raw_.pixel_format; }
    int32_t duration_ms() const { return raw_.duration_ms; }
    int32_t frame_index() const { return raw_.frame_index; }
    std::string error_code() const { return raw_.error_code; }
    std::string error_message() const { return raw_.error_message ? raw_.error_message : ""; }

private:
    sr_anim_frame_t raw_;
};

class AnimSnapshot {
public:
    AnimSnapshot() { std::memset(&raw_, 0, sizeof(raw_)); }
    ~AnimSnapshot() { reset(); }

    AnimSnapshot(const AnimSnapshot&) = delete;
    AnimSnapshot& operator=(const AnimSnapshot&) = delete;

    AnimSnapshot(AnimSnapshot&& other) noexcept : raw_(other.raw_)
    {
        std::memset(&other.raw_, 0, sizeof(other.raw_));
    }

    AnimSnapshot& operator=(AnimSnapshot&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            raw_ = other.raw_;
            std::memset(&other.raw_, 0, sizeof(other.raw_));
        }
        return *this;
    }

    void reset() { sr_c_anim_snapshot_free(&raw_); }

    sr_anim_snapshot_t* raw_mut() { reset(); return &raw_; }
    const sr_anim_snapshot_t& raw() const { return raw_; }

    bool is_valid() const { return raw_.is_valid != 0; }
    std::string format() const { return raw_.format; }
    int32_t width() const { return raw_.width; }
    int32_t height() const { return raw_.height; }
    int32_t orig_width() const { return raw_.orig_width; }
    int32_t orig_height() const { return raw_.orig_height; }
    bool is_animated() const { return raw_.is_animated != 0; }
    int32_t frame_count() const { return raw_.frame_count; }
    int32_t loop_count() const { return raw_.loop_count; }
    std::string error_code() const { return raw_.error_code; }
    std::string error_message() const { return raw_.error_message ? raw_.error_message : ""; }

private:
    sr_anim_snapshot_t raw_;
};

class AnimDecoder {
public:
    AnimDecoder() = default;
    AnimDecoder(
        const uint8_t* data,
        size_t size,
        int32_t max_edge = 0,
        int32_t max_width = 0,
        int32_t max_height = 0,
        int32_t auto_transform_override = -1,
        const char* pixel_format = "rgba")
        : handle_(sr_c_anim_create(data, size, max_edge, max_width, max_height, auto_transform_override, pixel_format))
    {}

    ~AnimDecoder() { destroy(); }

    AnimDecoder(const AnimDecoder&) = delete;
    AnimDecoder& operator=(const AnimDecoder&) = delete;

    AnimDecoder(AnimDecoder&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    AnimDecoder& operator=(AnimDecoder&& other) noexcept
    {
        if (this != &other)
        {
            destroy();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    explicit operator bool() const { return handle_ != nullptr; }

    AnimSnapshot snapshot() const
    {
        AnimSnapshot snap;
        if (handle_)
            sr_c_anim_get_snapshot(handle_, snap.raw_mut());
        return snap;
    }

    size_t expected_out_bytes() const
    {
        return handle_ ? sr_c_anim_expected_out_bytes(handle_) : 0;
    }

    AnimFrame next_frame()
    {
        AnimFrame frame;
        if (handle_)
            sr_c_anim_next_frame(handle_, frame.raw_mut());
        return frame;
    }

    AnimFrame next_frame_into(uint8_t* external_buf, size_t external_buf_size)
    {
        AnimFrame frame;
        if (handle_)
            sr_c_anim_next_frame_into(handle_, external_buf, external_buf_size, frame.raw_mut());
        return frame;
    }

    bool set_target_size(int32_t max_width, int32_t max_height, int32_t max_edge = 0)
    {
        return handle_ && sr_c_anim_set_target_size(handle_, max_width, max_height, max_edge) == SR_OK;
    }

    bool reset()
    {
        return handle_ && sr_c_anim_reset(handle_) == SR_OK;
    }

    void close()
    {
        if (handle_)
            sr_c_anim_close(handle_);
    }

    void destroy()
    {
        if (handle_)
        {
            sr_c_anim_destroy(handle_);
            handle_ = nullptr;
        }
    }

private:
    sr_anim_decoder_t* handle_ = nullptr;
};

/* Scoped lifecycle guard that calls sr_c_stop(1) on destruction. */
class ScopedRuntime {
public:
    ScopedRuntime() = default;
    ~ScopedRuntime()
    {
        if (active_)
            sr_c_stop(1);
    }

    ScopedRuntime(const ScopedRuntime&) = delete;
    ScopedRuntime& operator=(const ScopedRuntime&) = delete;

    int32_t start(int32_t gpu_id = 0, int32_t cpu_num = 0, int32_t decode_num = 1, int32_t proc_num = 1, int32_t encode_num = 1)
    {
        int32_t rc = sr_c_init();
        if (rc < 0 && gpu_id >= 0)
            gpu_id = -1;
        active_ = true;
        if (decode_num != 1 || proc_num != 1 || encode_num != 1)
        {
            int32_t trc = sr_c_set_thread_num(decode_num, proc_num, encode_num);
            if (trc != SR_OK)
                return trc;
        }
        return sr_c_init_set(gpu_id, cpu_num);
    }

    void stop(bool wait = true)
    {
        sr_c_stop(wait ? 1 : 0);
        active_ = false;
    }

private:
    bool active_ = false;
};

/* Convenience free functions */
inline uint32_t abi_version() { return sr_c_abi_version(); }
inline std::string version() { return sr_c_get_version(); }
inline uint32_t features() { return sr_c_get_features(); }
inline std::string last_error() { return detail::query_c_string(sr_c_get_last_error); }

inline std::vector<std::string> gpu_names()
{
    std::vector<std::string> out;
    int32_t count = sr_c_get_gpu_count();
    if (count <= 0)
        return out;
    out.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i)
        out.push_back(detail::query_c_string_by_id(sr_c_get_gpu_name, i));
    return out;
}

inline std::vector<ModelInfo> model_list()
{
    std::vector<ModelInfo> out;
    sr_model_info_t* raw_list = nullptr;
    size_t count = 0;
    if (sr_c_get_model_list(&raw_list, &count) != SR_OK || !raw_list)
        return out;
    out.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        ModelInfo info;
        info.index = raw_list[i].index;
        info.tta_index = raw_list[i].tta_index;
        info.name = raw_list[i].name ? raw_list[i].name : "";
        info.model_dir = raw_list[i].model_dir ? raw_list[i].model_dir : "";
        info.file_name = raw_list[i].file_name ? raw_list[i].file_name : "";
        info.engine = raw_list[i].engine;
        info.scale = raw_list[i].scale;
        info.noise = raw_list[i].noise;
        info.prepadding = raw_list[i].prepadding;
        info.is_builtin = raw_list[i].is_builtin != 0;
        info.is_auto_route = raw_list[i].is_auto_route != 0;
        out.push_back(std::move(info));
    }
    sr_c_model_list_free(raw_list, count);
    return out;
}

inline int32_t set_model_path(const std::string& utf8_path)
{
    return sr_c_set_model_path(utf8_path.c_str());
}

inline ProbeResult probe(const uint8_t* data, size_t size, int32_t auto_transform_override = -1)
{
    ProbeResult res;
    sr_c_probe(data, size, auto_transform_override, res.raw_mut());
    return res;
}

inline DecodeRawResult decode_raw(
    const uint8_t* data,
    size_t size,
    int32_t max_edge = 0,
    int32_t max_width = 0,
    int32_t max_height = 0,
    int32_t auto_transform_override = -1,
    const char* pixel_format = "auto",
    int32_t bit_depth = 8)
{
    DecodeRawResult res;
    sr_c_decode_raw(data, size, max_edge, max_width, max_height, auto_transform_override, pixel_format, bit_depth, res.raw_mut());
    return res;
}

inline TaskResult convert(
    const uint8_t* data,
    size_t size,
    const std::string& format = "",
    uint32_t out_width = 0,
    uint32_t out_height = 0,
    int32_t auto_transform_override = -1,
    int32_t quality_override = -1)
{
    TaskResult res;
    sr_c_convert(data, size, format.c_str(), out_width, out_height, auto_transform_override, quality_override, res.raw_mut());
    return res;
}

inline TaskResult process(
    const uint8_t* data,
    size_t size,
    int32_t model_index,
    float scale = 2.0f,
    const std::string& format = "",
    uint32_t out_width = 0,
    uint32_t out_height = 0,
    int32_t tile_size = 0,
    int32_t quality_override = -1)
{
    TaskResult res;
    sr_c_process(data, size, model_index, format.c_str(), out_width, out_height, scale, tile_size, quality_override, res.raw_mut());
    return res;
}

inline TaskResult process_raw(
    const uint8_t* data,
    size_t size,
    int32_t width,
    int32_t height,
    int32_t channels,
    int32_t model_index,
    float scale = 2.0f,
    uint32_t out_width = 0,
    uint32_t out_height = 0,
    int32_t bit_depth = 8,
    int32_t tile_size = 0)
{
    TaskResult res;
    sr_c_process_raw(data, size, width, height, channels, bit_depth, model_index, out_width, out_height, scale, tile_size, res.raw_mut());
    return res;
}

} // namespace sr

#endif /* SR_VULKAN_HPP */
