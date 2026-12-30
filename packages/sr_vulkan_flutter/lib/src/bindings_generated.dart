// AUTO-GENERATED-COMPATIBLE FFI BINDINGS FOR include/sr_vulkan_c.h
// Regenerate anytime with: `dart run ffigen --config ffigen.yaml`
// ignore_for_file: always_specify_types
// ignore_for_file: camel_case_types
// ignore_for_file: non_constant_identifier_names
// ignore_for_file: constant_identifier_names
// ignore_for_file: unused_field

import 'dart:ffi' as ffi;

const int SR_ABI_VERSION = 1;

final class sr_task_result_t extends ffi.Struct {
  external ffi.Pointer<ffi.Uint8> data;

  @ffi.Size()
  external int data_size;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> format;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> in_format;

  @ffi.Int32()
  external int in_width;

  @ffi.Int32()
  external int in_height;

  @ffi.Int32()
  external int out_width;

  @ffi.Int32()
  external int out_height;

  @ffi.Int32()
  external int bit_depth;

  @ffi.Int32()
  external int channels;

  @ffi.Int32()
  external int model_index;

  @ffi.Int32()
  external int requested_model_index;

  @ffi.Int32()
  external int is_animated;

  @ffi.Int32()
  external int back_id;

  @ffi.Double()
  external double tick;

  @ffi.Double()
  external double decode_tick;

  @ffi.Double()
  external double proc_tick;

  @ffi.Double()
  external double encode_tick;

  @ffi.Int32()
  external int is_success;

  @ffi.Array.multi([32])
  external ffi.Array<ffi.Char> error_code;

  external ffi.Pointer<ffi.Char> error_message;
}

final class sr_decode_raw_result_t extends ffi.Struct {
  external ffi.Pointer<ffi.Uint8> data;

  @ffi.Size()
  external int data_size;

  @ffi.Int32()
  external int width;

  @ffi.Int32()
  external int height;

  @ffi.Int32()
  external int channels;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> pixel_format;

  @ffi.Int32()
  external int orig_width;

  @ffi.Int32()
  external int orig_height;

  @ffi.Int32()
  external int bit_depth;

  @ffi.Int32()
  external int out_bit_depth;

  @ffi.Int32()
  external int has_alpha;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> format;

  @ffi.Int32()
  external int is_animated;

  @ffi.Int32()
  external int is_success;

  @ffi.Array.multi([32])
  external ffi.Array<ffi.Char> error_code;

  external ffi.Pointer<ffi.Char> error_message;
}

final class sr_probe_result_t extends ffi.Struct {
  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> format;

  @ffi.Int32()
  external int width;

  @ffi.Int32()
  external int height;

  @ffi.Int32()
  external int orig_width;

  @ffi.Int32()
  external int orig_height;

  @ffi.Int32()
  external int is_animated;

  @ffi.Int32()
  external int frame_count;

  @ffi.Int32()
  external int has_alpha;

  @ffi.Int32()
  external int bit_depth;

  @ffi.Int32()
  external int loop_count;

  @ffi.Int32()
  external int orientation;

  @ffi.Int32()
  external int has_dispose_prev;

  @ffi.Int32()
  external int is_success;

  @ffi.Array.multi([32])
  external ffi.Array<ffi.Char> error_code;

  external ffi.Pointer<ffi.Char> error_message;
}

final class sr_model_info_t extends ffi.Struct {
  @ffi.Int32()
  external int index;

  @ffi.Int32()
  external int tta_index;

  external ffi.Pointer<ffi.Char> name;

  external ffi.Pointer<ffi.Char> model_dir;

  external ffi.Pointer<ffi.Char> file_name;

  @ffi.Int32()
  external int engine;

  @ffi.Int32()
  external int scale;

  @ffi.Int32()
  external int noise;

  @ffi.Int32()
  external int prepadding;

  @ffi.Int32()
  external int is_builtin;

  @ffi.Int32()
  external int is_auto_route;
}

final class sr_queue_limits_t extends ffi.Struct {
  @ffi.Int32()
  external int max_tasks;

  @ffi.Uint64()
  external int max_bytes;

  @ffi.Int32()
  external int inflight_tasks;

  @ffi.Uint64()
  external int inflight_bytes;
}

final class sr_anim_decoder_s extends ffi.Opaque {}

final class sr_anim_snapshot_t extends ffi.Struct {
  @ffi.Int32()
  external int is_valid;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> format;

  @ffi.Int32()
  external int width;

  @ffi.Int32()
  external int height;

  @ffi.Int32()
  external int orig_width;

  @ffi.Int32()
  external int orig_height;

  @ffi.Int32()
  external int is_animated;

  @ffi.Int32()
  external int frame_count;

  @ffi.Int32()
  external int loop_count;

  @ffi.Array.multi([32])
  external ffi.Array<ffi.Char> error_code;

  external ffi.Pointer<ffi.Char> error_message;
}

final class sr_anim_frame_t extends ffi.Struct {
  @ffi.Int32()
  external int status;

  external ffi.Pointer<ffi.Uint8> pixels;

  @ffi.Size()
  external int pixels_size;

  @ffi.Int32()
  external int used_external_buf;

  @ffi.Int32()
  external int width;

  @ffi.Int32()
  external int height;

  @ffi.Int32()
  external int channels;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Char> pixel_format;

  @ffi.Int32()
  external int duration_ms;

  @ffi.Int32()
  external int frame_index;

  @ffi.Array.multi([32])
  external ffi.Array<ffi.Char> error_code;

  external ffi.Pointer<ffi.Char> error_message;
}

/// Low-level dart:ffi bindings to all 63 `sr_c_*` symbols in `sr_vulkan_c.h`.
class SrVulkanBindings {
  final ffi.Pointer<T> Function<T extends ffi.NativeType>(String symbolName)
      _lookup;

  SrVulkanBindings(ffi.DynamicLibrary dynamicLibrary)
      : _lookup = dynamicLibrary.lookup;

  SrVulkanBindings.fromLookup(
    ffi.Pointer<T> Function<T extends ffi.NativeType>(String symbolName) lookup,
  ) : _lookup = lookup;

  late final _sr_c_abi_version =
      _lookup<ffi.NativeFunction<ffi.Uint32 Function()>>('sr_c_abi_version')
          .asFunction<int Function()>();
  int sr_c_abi_version() => _sr_c_abi_version();

  late final _sr_c_get_version =
      _lookup<ffi.NativeFunction<ffi.Pointer<ffi.Char> Function()>>(
              'sr_c_get_version')
          .asFunction<ffi.Pointer<ffi.Char> Function()>();
  ffi.Pointer<ffi.Char> sr_c_get_version() => _sr_c_get_version();

  late final _sr_c_get_features =
      _lookup<ffi.NativeFunction<ffi.Uint32 Function()>>('sr_c_get_features')
          .asFunction<int Function()>();
  int sr_c_get_features() => _sr_c_get_features();

  late final _sr_c_init =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('sr_c_init')
          .asFunction<int Function()>();
  int sr_c_init() => _sr_c_init();

  late final _sr_c_set_thread_num = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Int32, ffi.Int32, ffi.Int32)>>(
      'sr_c_set_thread_num')
      .asFunction<int Function(int, int, int)>();
  int sr_c_set_thread_num(int decode_num, int proc_num, int encode_num) =>
      _sr_c_set_thread_num(decode_num, proc_num, encode_num);

  late final _sr_c_init_set =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32, ffi.Int32)>>(
              'sr_c_init_set')
          .asFunction<int Function(int, int)>();
  int sr_c_init_set(int gpu_id, int cpu_num) => _sr_c_init_set(gpu_id, cpu_num);

  late final _sr_c_stop =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>('sr_c_stop')
          .asFunction<int Function(int)>();
  int sr_c_stop(int wait) => _sr_c_stop(wait);

  late final _sr_c_clear =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('sr_c_clear')
          .asFunction<int Function()>();
  int sr_c_clear() => _sr_c_clear();

  late final _sr_c_get_lifecycle_state =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>(
              'sr_c_get_lifecycle_state')
          .asFunction<int Function()>();
  int sr_c_get_lifecycle_state() => _sr_c_get_lifecycle_state();

  late final _sr_c_set_debug =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_debug')
          .asFunction<int Function(int)>();
  int sr_c_set_debug(int enabled) => _sr_c_set_debug(enabled);

  late final _sr_c_get_last_error = _lookup<
          ffi.NativeFunction<
              ffi.Size Function(ffi.Pointer<ffi.Char>, ffi.Size)>>(
      'sr_c_get_last_error')
      .asFunction<int Function(ffi.Pointer<ffi.Char>, int)>();
  int sr_c_get_last_error(ffi.Pointer<ffi.Char> out_buf, int buf_cap) =>
      _sr_c_get_last_error(out_buf, buf_cap);

  late final _sr_c_get_gpu_count =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('sr_c_get_gpu_count')
          .asFunction<int Function()>();
  int sr_c_get_gpu_count() => _sr_c_get_gpu_count();

  late final _sr_c_get_gpu_name = _lookup<
          ffi.NativeFunction<
              ffi.Size Function(ffi.Int32, ffi.Pointer<ffi.Char>, ffi.Size)>>(
      'sr_c_get_gpu_name')
      .asFunction<int Function(int, ffi.Pointer<ffi.Char>, int)>();
  int sr_c_get_gpu_name(int gpu_id, ffi.Pointer<ffi.Char> out_buf, int buf_cap) =>
      _sr_c_get_gpu_name(gpu_id, out_buf, buf_cap);

  late final _sr_c_get_gpu_core_num =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_get_gpu_core_num')
          .asFunction<int Function(int)>();
  int sr_c_get_gpu_core_num(int gpu_id) => _sr_c_get_gpu_core_num(gpu_id);

  late final _sr_c_get_cpu_core_num =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('sr_c_get_cpu_core_num')
          .asFunction<int Function()>();
  int sr_c_get_cpu_core_num() => _sr_c_get_cpu_core_num();

  late final _sr_c_set_webp_quality =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_webp_quality')
          .asFunction<int Function(int)>();
  int sr_c_set_webp_quality(int quality) => _sr_c_set_webp_quality(quality);

  late final _sr_c_set_avif_quality =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_avif_quality')
          .asFunction<int Function(int)>();
  int sr_c_set_avif_quality(int quality) => _sr_c_set_avif_quality(quality);

  late final _sr_c_set_avif_speed =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_avif_speed')
          .asFunction<int Function(int)>();
  int sr_c_set_avif_speed(int speed) => _sr_c_set_avif_speed(speed);

  late final _sr_c_set_jpeg_quality =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_jpeg_quality')
          .asFunction<int Function(int)>();
  int sr_c_set_jpeg_quality(int quality) => _sr_c_set_jpeg_quality(quality);

  late final _sr_c_set_jxl_quality =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_jxl_quality')
          .asFunction<int Function(int)>();
  int sr_c_set_jxl_quality(int quality) => _sr_c_set_jxl_quality(quality);

  late final _sr_c_set_gif_quality =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_gif_quality')
          .asFunction<int Function(int)>();
  int sr_c_set_gif_quality(int quality) => _sr_c_set_gif_quality(quality);

  late final _sr_c_set_auto_transform =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_auto_transform')
          .asFunction<int Function(int)>();
  int sr_c_set_auto_transform(int enabled) => _sr_c_set_auto_transform(enabled);

  late final _sr_c_set_realcugan_syncgap =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_realcugan_syncgap')
          .asFunction<int Function(int)>();
  int sr_c_set_realcugan_syncgap(int syncgap) =>
      _sr_c_set_realcugan_syncgap(syncgap);

  late final _sr_c_set_max_decode_pixels =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Uint64)>>(
              'sr_c_set_max_decode_pixels')
          .asFunction<int Function(int)>();
  int sr_c_set_max_decode_pixels(int max_pixels) =>
      _sr_c_set_max_decode_pixels(max_pixels);

  late final _sr_c_get_max_decode_pixels =
      _lookup<ffi.NativeFunction<ffi.Uint64 Function()>>(
              'sr_c_get_max_decode_pixels')
          .asFunction<int Function()>();
  int sr_c_get_max_decode_pixels() => _sr_c_get_max_decode_pixels();

  late final _sr_c_set_model_cache_size =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_set_model_cache_size')
          .asFunction<int Function(int)>();
  int sr_c_set_model_cache_size(int max_cache) =>
      _sr_c_set_model_cache_size(max_cache);

  late final _sr_c_get_model_cache_size =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>(
              'sr_c_get_model_cache_size')
          .asFunction<int Function()>();
  int sr_c_get_model_cache_size() => _sr_c_get_model_cache_size();

  late final _sr_c_set_queue_limits =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32, ffi.Uint64)>>(
              'sr_c_set_queue_limits')
          .asFunction<int Function(int, int)>();
  int sr_c_set_queue_limits(int max_tasks, int max_bytes) =>
      _sr_c_set_queue_limits(max_tasks, max_bytes);

  late final _sr_c_get_queue_limits = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_queue_limits_t>)>>(
      'sr_c_get_queue_limits')
      .asFunction<int Function(ffi.Pointer<sr_queue_limits_t>)>();
  int sr_c_get_queue_limits(ffi.Pointer<sr_queue_limits_t> out_limits) =>
      _sr_c_get_queue_limits(out_limits);

  late final _sr_c_set_model_path =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Pointer<ffi.Char>)>>(
              'sr_c_set_model_path')
          .asFunction<int Function(ffi.Pointer<ffi.Char>)>();
  int sr_c_set_model_path(ffi.Pointer<ffi.Char> utf8_path) =>
      _sr_c_set_model_path(utf8_path);

  late final _sr_c_register_model = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Char>,
                  ffi.Pointer<ffi.Char>,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>)>>('sr_c_register_model')
      .asFunction<
          int Function(ffi.Pointer<ffi.Char>, ffi.Pointer<ffi.Char>, int, int,
              int, int, ffi.Pointer<ffi.Char>)>();
  int sr_c_register_model(
    ffi.Pointer<ffi.Char> model_name,
    ffi.Pointer<ffi.Char> model_dir_utf8,
    int scale,
    int prepadding,
    int engine,
    int noise,
    ffi.Pointer<ffi.Char> file_name,
  ) =>
      _sr_c_register_model(
        model_name,
        model_dir_utf8,
        scale,
        prepadding,
        engine,
        noise,
        file_name,
      );

  late final _sr_c_unregister_model =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Int32)>>(
              'sr_c_unregister_model')
          .asFunction<int Function(int)>();
  int sr_c_unregister_model(int model_index) =>
      _sr_c_unregister_model(model_index);

  late final _sr_c_get_model_name = _lookup<
          ffi.NativeFunction<
              ffi.Size Function(ffi.Int32, ffi.Pointer<ffi.Char>, ffi.Size)>>(
      'sr_c_get_model_name')
      .asFunction<int Function(int, ffi.Pointer<ffi.Char>, int)>();
  int sr_c_get_model_name(
          int model_index, ffi.Pointer<ffi.Char> out_buf, int buf_cap) =>
      _sr_c_get_model_name(model_index, out_buf, buf_cap);

  late final _sr_c_find_model_by_name =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Pointer<ffi.Char>)>>(
              'sr_c_find_model_by_name')
          .asFunction<int Function(ffi.Pointer<ffi.Char>)>();
  int sr_c_find_model_by_name(ffi.Pointer<ffi.Char> model_name) =>
      _sr_c_find_model_by_name(model_name);

  late final _sr_c_get_model_list = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<ffi.Pointer<sr_model_info_t>>,
                  ffi.Pointer<ffi.Size>)>>('sr_c_get_model_list')
      .asFunction<
          int Function(ffi.Pointer<ffi.Pointer<sr_model_info_t>>,
              ffi.Pointer<ffi.Size>)>();
  int sr_c_get_model_list(
    ffi.Pointer<ffi.Pointer<sr_model_info_t>> out_list,
    ffi.Pointer<ffi.Size> out_count,
  ) =>
      _sr_c_get_model_list(out_list, out_count);

  late final _sr_c_model_list_free = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_model_info_t>, ffi.Size)>>(
      'sr_c_model_list_free')
      .asFunction<void Function(ffi.Pointer<sr_model_info_t>, int)>();
  void sr_c_model_list_free(ffi.Pointer<sr_model_info_t> list, int count) =>
      _sr_c_model_list_free(list, count);

  late final _sr_c_add = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>,
                  ffi.Uint32,
                  ffi.Uint32,
                  ffi.Float,
                  ffi.Int32,
                  ffi.Int32)>>('sr_c_add')
      .asFunction<
          int Function(ffi.Pointer<ffi.Uint8>, int, int, int,
              ffi.Pointer<ffi.Char>, int, int, double, int, int)>();
  int sr_c_add(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int back_id,
    int model_index,
    ffi.Pointer<ffi.Char> format,
    int out_width,
    int out_height,
    double scale,
    int tile_size,
    int quality_override,
  ) =>
      _sr_c_add(
        data,
        size,
        back_id,
        model_index,
        format,
        out_width,
        out_height,
        scale,
        tile_size,
        quality_override,
      );

  late final _sr_c_load = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_task_result_t>, ffi.Int32)>>(
      'sr_c_load')
      .asFunction<int Function(ffi.Pointer<sr_task_result_t>, int)>();
  int sr_c_load(ffi.Pointer<sr_task_result_t> out_result, int non_blocking) =>
      _sr_c_load(out_result, non_blocking);

  late final _sr_c_remove = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<ffi.Int32>, ffi.Size)>>(
      'sr_c_remove')
      .asFunction<int Function(ffi.Pointer<ffi.Int32>, int)>();
  int sr_c_remove(ffi.Pointer<ffi.Int32> back_ids, int count) =>
      _sr_c_remove(back_ids, count);

  late final _sr_c_remove_wait = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<ffi.Int32>, ffi.Size)>>(
      'sr_c_remove_wait')
      .asFunction<int Function(ffi.Pointer<ffi.Int32>, int)>();
  int sr_c_remove_wait(ffi.Pointer<ffi.Int32> back_ids, int count) =>
      _sr_c_remove_wait(back_ids, count);

  late final _sr_c_process = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>,
                  ffi.Uint32,
                  ffi.Uint32,
                  ffi.Float,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<sr_task_result_t>)>>('sr_c_process')
      .asFunction<
          int Function(
              ffi.Pointer<ffi.Uint8>,
              int,
              int,
              ffi.Pointer<ffi.Char>,
              int,
              int,
              double,
              int,
              int,
              ffi.Pointer<sr_task_result_t>)>();
  int sr_c_process(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int model_index,
    ffi.Pointer<ffi.Char> format,
    int out_width,
    int out_height,
    double scale,
    int tile_size,
    int quality_override,
    ffi.Pointer<sr_task_result_t> out_result,
  ) =>
      _sr_c_process(
        data,
        size,
        model_index,
        format,
        out_width,
        out_height,
        scale,
        tile_size,
        quality_override,
        out_result,
      );

  late final _sr_c_process_raw = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Uint32,
                  ffi.Uint32,
                  ffi.Float,
                  ffi.Int32,
                  ffi.Pointer<sr_task_result_t>)>>('sr_c_process_raw')
      .asFunction<
          int Function(
              ffi.Pointer<ffi.Uint8>,
              int,
              int,
              int,
              int,
              int,
              int,
              int,
              int,
              double,
              int,
              ffi.Pointer<sr_task_result_t>)>();
  int sr_c_process_raw(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int width,
    int height,
    int channels,
    int bit_depth,
    int model_index,
    int out_width,
    int out_height,
    double scale,
    int tile_size,
    ffi.Pointer<sr_task_result_t> out_result,
  ) =>
      _sr_c_process_raw(
        data,
        size,
        width,
        height,
        channels,
        bit_depth,
        model_index,
        out_width,
        out_height,
        scale,
        tile_size,
        out_result,
      );

  late final _sr_c_convert = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Pointer<ffi.Char>,
                  ffi.Uint32,
                  ffi.Uint32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<sr_task_result_t>)>>('sr_c_convert')
      .asFunction<
          int Function(ffi.Pointer<ffi.Uint8>, int, ffi.Pointer<ffi.Char>, int,
              int, int, int, ffi.Pointer<sr_task_result_t>)>();
  int sr_c_convert(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    ffi.Pointer<ffi.Char> format,
    int out_width,
    int out_height,
    int auto_transform_override,
    int quality_override,
    ffi.Pointer<sr_task_result_t> out_result,
  ) =>
      _sr_c_convert(
        data,
        size,
        format,
        out_width,
        out_height,
        auto_transform_override,
        quality_override,
        out_result,
      );

  late final _sr_c_convert_slices = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Pointer<ffi.Int32>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>,
                  ffi.Pointer<ffi.Char>,
                  ffi.Uint32,
                  ffi.Uint32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<sr_task_result_t>)>>('sr_c_convert_slices')
      .asFunction<
          int Function(
              ffi.Pointer<ffi.Uint8>,
              int,
              ffi.Pointer<ffi.Int32>,
              int,
              int,
              ffi.Pointer<ffi.Char>,
              ffi.Pointer<ffi.Char>,
              int,
              int,
              int,
              int,
              ffi.Pointer<sr_task_result_t>)>();
  int sr_c_convert_slices(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    ffi.Pointer<ffi.Int32> order,
    int order_len,
    int reverse_num,
    ffi.Pointer<ffi.Char> axis,
    ffi.Pointer<ffi.Char> format,
    int out_width,
    int out_height,
    int auto_transform_override,
    int quality_override,
    ffi.Pointer<sr_task_result_t> out_result,
  ) =>
      _sr_c_convert_slices(
        data,
        size,
        order,
        order_len,
        reverse_num,
        axis,
        format,
        out_width,
        out_height,
        auto_transform_override,
        quality_override,
        out_result,
      );

  late final _sr_c_decode_raw = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>,
                  ffi.Int32,
                  ffi.Pointer<sr_decode_raw_result_t>)>>('sr_c_decode_raw')
      .asFunction<
          int Function(ffi.Pointer<ffi.Uint8>, int, int, int, int, int,
              ffi.Pointer<ffi.Char>, int, ffi.Pointer<sr_decode_raw_result_t>)>();
  int sr_c_decode_raw(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int max_edge,
    int max_width,
    int max_height,
    int auto_transform_override,
    ffi.Pointer<ffi.Char> pixel_format,
    int bit_depth,
    ffi.Pointer<sr_decode_raw_result_t> out_result,
  ) =>
      _sr_c_decode_raw(
        data,
        size,
        max_edge,
        max_width,
        max_height,
        auto_transform_override,
        pixel_format,
        bit_depth,
        out_result,
      );

  late final _sr_c_probe = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<ffi.Uint8>, ffi.Size, ffi.Int32,
                  ffi.Pointer<sr_probe_result_t>)>>('sr_c_probe')
      .asFunction<
          int Function(ffi.Pointer<ffi.Uint8>, int, int,
              ffi.Pointer<sr_probe_result_t>)>();
  int sr_c_probe(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int auto_transform_override,
    ffi.Pointer<sr_probe_result_t> out_result,
  ) =>
      _sr_c_probe(data, size, auto_transform_override, out_result);

  late final _sr_c_task_result_free = _lookup<
          ffi.NativeFunction<ffi.Void Function(ffi.Pointer<sr_task_result_t>)>>(
      'sr_c_task_result_free')
      .asFunction<void Function(ffi.Pointer<sr_task_result_t>)>();
  void sr_c_task_result_free(ffi.Pointer<sr_task_result_t> result) =>
      _sr_c_task_result_free(result);

  late final _sr_c_decode_raw_result_free = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_decode_raw_result_t>)>>(
      'sr_c_decode_raw_result_free')
      .asFunction<void Function(ffi.Pointer<sr_decode_raw_result_t>)>();
  void sr_c_decode_raw_result_free(
          ffi.Pointer<sr_decode_raw_result_t> result) =>
      _sr_c_decode_raw_result_free(result);

  late final _sr_c_probe_result_free = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_probe_result_t>)>>(
      'sr_c_probe_result_free')
      .asFunction<void Function(ffi.Pointer<sr_probe_result_t>)>();
  void sr_c_probe_result_free(ffi.Pointer<sr_probe_result_t> result) =>
      _sr_c_probe_result_free(result);

  late final _sr_c_anim_create = _lookup<
          ffi.NativeFunction<
              ffi.Pointer<sr_anim_decoder_s> Function(
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Int32,
                  ffi.Pointer<ffi.Char>)>>('sr_c_anim_create')
      .asFunction<
          ffi.Pointer<sr_anim_decoder_s> Function(ffi.Pointer<ffi.Uint8>, int,
              int, int, int, int, ffi.Pointer<ffi.Char>)>();
  ffi.Pointer<sr_anim_decoder_s> sr_c_anim_create(
    ffi.Pointer<ffi.Uint8> data,
    int size,
    int max_edge,
    int max_width,
    int max_height,
    int auto_transform_override,
    ffi.Pointer<ffi.Char> pixel_format,
  ) =>
      _sr_c_anim_create(
        data,
        size,
        max_edge,
        max_width,
        max_height,
        auto_transform_override,
        pixel_format,
      );

  late final _sr_c_anim_get_snapshot = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_anim_decoder_s>,
                  ffi.Pointer<sr_anim_snapshot_t>)>>('sr_c_anim_get_snapshot')
      .asFunction<
          int Function(ffi.Pointer<sr_anim_decoder_s>,
              ffi.Pointer<sr_anim_snapshot_t>)>();
  int sr_c_anim_get_snapshot(
    ffi.Pointer<sr_anim_decoder_s> dec,
    ffi.Pointer<sr_anim_snapshot_t> out_snapshot,
  ) =>
      _sr_c_anim_get_snapshot(dec, out_snapshot);

  late final _sr_c_anim_snapshot_free = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_anim_snapshot_t>)>>(
      'sr_c_anim_snapshot_free')
      .asFunction<void Function(ffi.Pointer<sr_anim_snapshot_t>)>();
  void sr_c_anim_snapshot_free(ffi.Pointer<sr_anim_snapshot_t> snapshot) =>
      _sr_c_anim_snapshot_free(snapshot);

  late final _sr_c_anim_expected_out_bytes = _lookup<
          ffi.NativeFunction<
              ffi.Size Function(ffi.Pointer<sr_anim_decoder_s>)>>(
      'sr_c_anim_expected_out_bytes')
      .asFunction<int Function(ffi.Pointer<sr_anim_decoder_s>)>();
  int sr_c_anim_expected_out_bytes(ffi.Pointer<sr_anim_decoder_s> dec) =>
      _sr_c_anim_expected_out_bytes(dec);

  late final _sr_c_anim_next_frame = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_anim_decoder_s>,
                  ffi.Pointer<sr_anim_frame_t>)>>('sr_c_anim_next_frame')
      .asFunction<
          int Function(
              ffi.Pointer<sr_anim_decoder_s>, ffi.Pointer<sr_anim_frame_t>)>();
  int sr_c_anim_next_frame(
    ffi.Pointer<sr_anim_decoder_s> dec,
    ffi.Pointer<sr_anim_frame_t> out_frame,
  ) =>
      _sr_c_anim_next_frame(dec, out_frame);

  late final _sr_c_anim_next_frame_into = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(
                  ffi.Pointer<sr_anim_decoder_s>,
                  ffi.Pointer<ffi.Uint8>,
                  ffi.Size,
                  ffi.Pointer<sr_anim_frame_t>)>>('sr_c_anim_next_frame_into')
      .asFunction<
          int Function(ffi.Pointer<sr_anim_decoder_s>, ffi.Pointer<ffi.Uint8>,
              int, ffi.Pointer<sr_anim_frame_t>)>();
  int sr_c_anim_next_frame_into(
    ffi.Pointer<sr_anim_decoder_s> dec,
    ffi.Pointer<ffi.Uint8> external_buf,
    int external_buf_size,
    ffi.Pointer<sr_anim_frame_t> out_frame,
  ) =>
      _sr_c_anim_next_frame_into(
          dec, external_buf, external_buf_size, out_frame);

  late final _sr_c_anim_frame_free = _lookup<
          ffi.NativeFunction<ffi.Void Function(ffi.Pointer<sr_anim_frame_t>)>>(
      'sr_c_anim_frame_free')
      .asFunction<void Function(ffi.Pointer<sr_anim_frame_t>)>();
  void sr_c_anim_frame_free(ffi.Pointer<sr_anim_frame_t> frame) =>
      _sr_c_anim_frame_free(frame);

  late final _sr_c_anim_set_target_size = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_anim_decoder_s>, ffi.Int32,
                  ffi.Int32, ffi.Int32)>>('sr_c_anim_set_target_size')
      .asFunction<
          int Function(ffi.Pointer<sr_anim_decoder_s>, int, int, int)>();
  int sr_c_anim_set_target_size(
    ffi.Pointer<sr_anim_decoder_s> dec,
    int max_width,
    int max_height,
    int max_edge,
  ) =>
      _sr_c_anim_set_target_size(dec, max_width, max_height, max_edge);

  late final _sr_c_anim_reset = _lookup<
          ffi.NativeFunction<
              ffi.Int32 Function(ffi.Pointer<sr_anim_decoder_s>)>>(
      'sr_c_anim_reset')
      .asFunction<int Function(ffi.Pointer<sr_anim_decoder_s>)>();
  int sr_c_anim_reset(ffi.Pointer<sr_anim_decoder_s> dec) =>
      _sr_c_anim_reset(dec);

  late final _sr_c_anim_close = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_anim_decoder_s>)>>(
      'sr_c_anim_close')
      .asFunction<void Function(ffi.Pointer<sr_anim_decoder_s>)>();
  void sr_c_anim_close(ffi.Pointer<sr_anim_decoder_s> dec) =>
      _sr_c_anim_close(dec);

  late final _sr_c_anim_destroy = _lookup<
          ffi.NativeFunction<
              ffi.Void Function(ffi.Pointer<sr_anim_decoder_s>)>>(
      'sr_c_anim_destroy')
      .asFunction<void Function(ffi.Pointer<sr_anim_decoder_s>)>();
  void sr_c_anim_destroy(ffi.Pointer<sr_anim_decoder_s> dec) =>
      _sr_c_anim_destroy(dec);

  late final _sr_c_register_heif_library =
      _lookup<ffi.NativeFunction<ffi.Int32 Function(ffi.Pointer<ffi.Char>)>>(
              'sr_c_register_heif_library')
          .asFunction<int Function(ffi.Pointer<ffi.Char>)>();
  int sr_c_register_heif_library(ffi.Pointer<ffi.Char> utf8_path) =>
      _sr_c_register_heif_library(utf8_path);

  late final _sr_c_has_heif_plugin =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('sr_c_has_heif_plugin')
          .asFunction<int Function()>();
  int sr_c_has_heif_plugin() => _sr_c_has_heif_plugin();

  late final _sr_c_get_heif_version = _lookup<
          ffi.NativeFunction<
              ffi.Size Function(ffi.Pointer<ffi.Char>, ffi.Size)>>(
      'sr_c_get_heif_version')
      .asFunction<int Function(ffi.Pointer<ffi.Char>, int)>();
  int sr_c_get_heif_version(ffi.Pointer<ffi.Char> out_buf, int buf_cap) =>
      _sr_c_get_heif_version(out_buf, buf_cap);
}
