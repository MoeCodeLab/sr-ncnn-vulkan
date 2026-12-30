/*
 * sr-vulkan Stable C ABI (C11 / C++ / Dart FFI compatible)
 *
 * All exported functions use UTF-8 paths across all platforms and catch internal
 * C++ exceptions at the ABI boundary. Buffers allocated by the library MUST be
 * released with their matching sr_c_*_free() functions.
 */
#ifndef SR_VULKAN_C_H
#define SR_VULKAN_C_H

#include <stddef.h>
#include <stdint.h>

#include "sr_vulkan_models.h"

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(SR_CAPI_STATIC)
    #define SR_API
  #elif defined(SR_CAPI_EXPORTS)
    #define SR_API __declspec(dllexport)
  #else
    #define SR_API __declspec(dllimport)
  #endif
#else
  #if defined(__APPLE__) && defined(SR_CAPI_STATIC) && defined(SR_CAPI_EXPORTS)
    #define SR_API __attribute__((visibility("default"), used))
  #elif defined(__GNUC__) && __GNUC__ >= 4
    #define SR_API __attribute__((visibility("default")))
  #else
    #define SR_API
  #endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SR_ABI_VERSION 1u

typedef enum sr_status_t {
    SR_OK = 0,
    SR_ERR_GENERIC = -1,
    SR_ERR_INVALID_ARG = -2,
    SR_ERR_OOM = -3,
    SR_ERR_QUEUE_FULL = -4,
    SR_ERR_NOT_INIT = -5,
    SR_ERR_UNSUPPORTED = -6,
    SR_ERR_IO = -7,
    SR_ERR_MODEL = -8,
    SR_ERR_DEVICE_LOST = -9,
    SR_ERR_STOPPED = -10,
    SR_ERR_WOULD_BLOCK = -11,
    SR_ERR_INTERNAL = -12
} sr_status_t;

typedef enum sr_lifecycle_state_t {
    SR_STATE_UNINIT = 0,
    SR_STATE_INITED = 1,
    SR_STATE_READY = 2,
    SR_STATE_STOPPING = 3
} sr_lifecycle_state_t;

typedef enum sr_engine_t {
    SR_ENGINE_WAIFU2X = 0,
    SR_ENGINE_REALCUGAN = 1,
    SR_ENGINE_REALSR = 2,
    SR_ENGINE_REALESRGAN = 3
} sr_engine_t;

typedef enum sr_feature_flags_t {
    SR_FEATURE_SYNC_STOP   = 1u << 0,
    SR_FEATURE_AVIF_DECODE = 1u << 1,
    SR_FEATURE_AVIF_ENCODE = 1u << 2,
    SR_FEATURE_JXL         = 1u << 3,
    SR_FEATURE_TIFF        = 1u << 4,
    SR_FEATURE_OPENJPEG    = 1u << 5,
    SR_FEATURE_HEIF_PLUGIN = 1u << 6,
    SR_FEATURE_VULKAN      = 1u << 7
} sr_feature_flags_t;

typedef enum sr_anim_frame_status_t {
    SR_ANIM_FRAME_OK = 0,
    SR_ANIM_FRAME_EOF = 1,
    SR_ANIM_FRAME_ERR = 2
} sr_anim_frame_status_t;

typedef struct sr_task_result_t {
    uint8_t* data;
    size_t data_size;
    char format[16];
    char in_format[16];
    int32_t in_width;
    int32_t in_height;
    int32_t out_width;
    int32_t out_height;
    int32_t bit_depth;
    int32_t channels;
    int32_t model_index;
    int32_t requested_model_index;
    int32_t is_animated;
    int32_t back_id;
    double tick;
    double decode_tick;
    double proc_tick;
    double encode_tick;
    int32_t is_success;
    char error_code[32];
    char* error_message;
} sr_task_result_t;

typedef struct sr_decode_raw_result_t {
    uint8_t* data;
    size_t data_size;
    int32_t width;
    int32_t height;
    int32_t channels;
    char pixel_format[16];
    int32_t orig_width;
    int32_t orig_height;
    int32_t bit_depth;
    int32_t out_bit_depth;
    int32_t has_alpha;
    char format[16];
    int32_t is_animated;
    int32_t is_success;
    char error_code[32];
    char* error_message;
} sr_decode_raw_result_t;

typedef struct sr_probe_result_t {
    char format[16];
    int32_t width;
    int32_t height;
    int32_t orig_width;
    int32_t orig_height;
    int32_t is_animated;
    int32_t frame_count;
    int32_t has_alpha;
    int32_t bit_depth;
    int32_t loop_count;
    int32_t orientation;
    int32_t has_dispose_prev;
    int32_t is_success;
    char error_code[32];
    char* error_message;
} sr_probe_result_t;

typedef struct sr_model_info_t {
    int32_t index;
    int32_t tta_index;
    char* name;
    char* model_dir;
    char* file_name;
    sr_engine_t engine;
    int32_t scale;
    int32_t noise;
    int32_t prepadding;
    int32_t is_builtin;
    int32_t is_auto_route;
} sr_model_info_t;

typedef struct sr_queue_limits_t {
    int32_t max_tasks;
    uint64_t max_bytes;
    int32_t inflight_tasks;
    uint64_t inflight_bytes;
} sr_queue_limits_t;

typedef struct sr_anim_decoder_s sr_anim_decoder_t;

typedef struct sr_anim_snapshot_t {
    int32_t is_valid;
    char format[16];
    int32_t width;
    int32_t height;
    int32_t orig_width;
    int32_t orig_height;
    int32_t is_animated;
    int32_t frame_count;
    int32_t loop_count;
    char error_code[32];
    char* error_message;
} sr_anim_snapshot_t;

typedef struct sr_anim_frame_t {
    sr_anim_frame_status_t status;
    uint8_t* pixels;
    size_t pixels_size;
    int32_t used_external_buf;
    int32_t width;
    int32_t height;
    int32_t channels;
    char pixel_format[16];
    int32_t duration_ms;
    int32_t frame_index;
    char error_code[32];
    char* error_message;
} sr_anim_frame_t;

/* -------------------------------------------------------------------------
 * Version & capability queries (stateless; no init required)
 * ------------------------------------------------------------------------- */
SR_API uint32_t sr_c_abi_version(void);
SR_API const char* sr_c_get_version(void);
SR_API uint32_t sr_c_get_features(void);

/* -------------------------------------------------------------------------
 * Lifecycle & diagnostics
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_init(void);
SR_API int32_t sr_c_set_thread_num(int32_t decode_num, int32_t proc_num, int32_t encode_num);
SR_API int32_t sr_c_init_set(int32_t gpu_id, int32_t cpu_num);
SR_API int32_t sr_c_stop(int32_t wait);
SR_API int32_t sr_c_clear(void);
SR_API sr_lifecycle_state_t sr_c_get_lifecycle_state(void);
SR_API int32_t sr_c_set_debug(int32_t enabled);

/* Copies the last error message into out_buf (always NUL-terminated when buf_cap > 0).
 * Returns the full message length excluding NUL terminator. */
SR_API size_t sr_c_get_last_error(char* out_buf, size_t buf_cap);

/* -------------------------------------------------------------------------
 * Hardware queries (requires sr_c_init())
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_get_gpu_count(void);
SR_API size_t sr_c_get_gpu_name(int32_t gpu_id, char* out_buf, size_t buf_cap);
SR_API int32_t sr_c_get_gpu_core_num(int32_t gpu_id);
SR_API int32_t sr_c_get_cpu_core_num(void);

/* -------------------------------------------------------------------------
 * Global codec, safety, cache & queue settings
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_set_webp_quality(int32_t quality);
SR_API int32_t sr_c_set_avif_quality(int32_t quality);
SR_API int32_t sr_c_set_avif_speed(int32_t speed);
SR_API int32_t sr_c_set_jpeg_quality(int32_t quality);
SR_API int32_t sr_c_set_jxl_quality(int32_t quality);
SR_API int32_t sr_c_set_gif_quality(int32_t quality);
SR_API int32_t sr_c_set_auto_transform(int32_t enabled);
SR_API int32_t sr_c_set_realcugan_syncgap(int32_t syncgap);
SR_API int32_t sr_c_set_max_decode_pixels(uint64_t max_pixels);
SR_API uint64_t sr_c_get_max_decode_pixels(void);
SR_API int32_t sr_c_set_model_cache_size(int32_t max_cache);
SR_API int32_t sr_c_get_model_cache_size(void);
SR_API int32_t sr_c_set_queue_limits(int32_t max_tasks, uint64_t max_bytes);
SR_API int32_t sr_c_get_queue_limits(sr_queue_limits_t* out_limits);

/* -------------------------------------------------------------------------
 * Model path & registry management
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_set_model_path(const char* utf8_path);
SR_API int32_t sr_c_register_model(
    const char* model_name,
    const char* model_dir_utf8,
    int32_t scale,
    int32_t prepadding,
    sr_engine_t engine,
    int32_t noise,
    const char* file_name);
SR_API int32_t sr_c_unregister_model(int32_t model_index);
SR_API size_t sr_c_get_model_name(int32_t model_index, char* out_buf, size_t buf_cap);
SR_API int32_t sr_c_find_model_by_name(const char* model_name);
SR_API int32_t sr_c_get_model_list(sr_model_info_t** out_list, size_t* out_count);
SR_API void sr_c_model_list_free(sr_model_info_t* list, size_t count);

/* -------------------------------------------------------------------------
 * Asynchronous super-resolution pipeline (requires sr_c_init() + sr_c_init_set())
 * ------------------------------------------------------------------------- */
/* Returns positive task ID (> 0) on success, or negative sr_status_t on error. */
SR_API int32_t sr_c_add(
    const uint8_t* data,
    size_t size,
    int32_t back_id,
    int32_t model_index,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    int32_t quality_override);

/* Returns SR_OK when a result was popped into out_result, SR_ERR_WOULD_BLOCK when
 * non_blocking != 0 and no result is ready, or negative sr_status_t on error/stop. */
SR_API int32_t sr_c_load(sr_task_result_t* out_result, int32_t non_blocking);
SR_API int32_t sr_c_remove(const int32_t* back_ids, size_t count);
SR_API int32_t sr_c_remove_wait(const int32_t* back_ids, size_t count);

/* -------------------------------------------------------------------------
 * Synchronous super-resolution (requires sr_c_init() + sr_c_init_set())
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_process(
    const uint8_t* data,
    size_t size,
    int32_t model_index,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    int32_t quality_override,
    sr_task_result_t* out_result);

SR_API int32_t sr_c_process_raw(
    const uint8_t* data,
    size_t size,
    int32_t width,
    int32_t height,
    int32_t channels,
    int32_t bit_depth,
    int32_t model_index,
    uint32_t out_width,
    uint32_t out_height,
    float scale,
    int32_t tile_size,
    sr_task_result_t* out_result);

/* -------------------------------------------------------------------------
 * Stateless CPU image codecs (no init/init_set required)
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_convert(
    const uint8_t* data,
    size_t size,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    int32_t auto_transform_override,
    int32_t quality_override,
    sr_task_result_t* out_result);

SR_API int32_t sr_c_convert_slices(
    const uint8_t* data,
    size_t size,
    const int32_t* order,
    size_t order_len,
    int32_t reverse_num,
    const char* axis,
    const char* format,
    uint32_t out_width,
    uint32_t out_height,
    int32_t auto_transform_override,
    int32_t quality_override,
    sr_task_result_t* out_result);

SR_API int32_t sr_c_decode_raw(
    const uint8_t* data,
    size_t size,
    int32_t max_edge,
    int32_t max_width,
    int32_t max_height,
    int32_t auto_transform_override,
    const char* pixel_format,
    int32_t bit_depth,
    sr_decode_raw_result_t* out_result);

SR_API int32_t sr_c_probe(
    const uint8_t* data,
    size_t size,
    int32_t auto_transform_override,
    sr_probe_result_t* out_result);

SR_API void sr_c_task_result_free(sr_task_result_t* result);
SR_API void sr_c_decode_raw_result_free(sr_decode_raw_result_t* result);
SR_API void sr_c_probe_result_free(sr_probe_result_t* result);

/* -------------------------------------------------------------------------
 * Streaming animated image decoder (stateless; no init required)
 * ------------------------------------------------------------------------- */
SR_API sr_anim_decoder_t* sr_c_anim_create(
    const uint8_t* data,
    size_t size,
    int32_t max_edge,
    int32_t max_width,
    int32_t max_height,
    int32_t auto_transform_override,
    const char* pixel_format);

SR_API int32_t sr_c_anim_get_snapshot(sr_anim_decoder_t* dec, sr_anim_snapshot_t* out_snapshot);
SR_API void sr_c_anim_snapshot_free(sr_anim_snapshot_t* snapshot);
SR_API size_t sr_c_anim_expected_out_bytes(sr_anim_decoder_t* dec);
SR_API int32_t sr_c_anim_next_frame(sr_anim_decoder_t* dec, sr_anim_frame_t* out_frame);
SR_API int32_t sr_c_anim_next_frame_into(
    sr_anim_decoder_t* dec,
    uint8_t* external_buf,
    size_t external_buf_size,
    sr_anim_frame_t* out_frame);
SR_API void sr_c_anim_frame_free(sr_anim_frame_t* frame);
SR_API int32_t sr_c_anim_set_target_size(
    sr_anim_decoder_t* dec,
    int32_t max_width,
    int32_t max_height,
    int32_t max_edge);
SR_API int32_t sr_c_anim_reset(sr_anim_decoder_t* dec);
SR_API void sr_c_anim_close(sr_anim_decoder_t* dec);
SR_API void sr_c_anim_destroy(sr_anim_decoder_t* dec);

/* -------------------------------------------------------------------------
 * Optional runtime HEIF plugin loader
 * ------------------------------------------------------------------------- */
SR_API int32_t sr_c_register_heif_library(const char* utf8_path);
SR_API int32_t sr_c_has_heif_plugin(void);
SR_API size_t sr_c_get_heif_version(char* out_buf, size_t buf_cap);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SR_VULKAN_C_H */
