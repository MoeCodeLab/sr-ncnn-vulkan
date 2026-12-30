import 'dart:convert';
import 'dart:ffi' as ffi;
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'bindings_generated.dart';
import 'native_library.dart';
import 'types.dart';

String _readFixedCharArray(ffi.Array<ffi.Char> arr, int maxLen) {
  final bytes = <int>[];
  for (var i = 0; i < maxLen; i++) {
    final c = arr[i];
    if (c == 0) break;
    bytes.add(c & 0xFF);
  }
  return utf8.decode(bytes, allowMalformed: true);
}

String _readCString(ffi.Pointer<ffi.Char> ptr) {
  if (ptr == ffi.nullptr) return '';
  return ptr.cast<Utf8>().toDartString();
}

String _queryString(int Function(ffi.Pointer<ffi.Char>, int) fn) {
  final len = fn(ffi.nullptr, 0);
  if (len <= 0) return '';
  final buf = calloc<ffi.Char>(len + 1);
  try {
    fn(buf, len + 1);
    return buf.cast<Utf8>().toDartString();
  } finally {
    calloc.free(buf);
  }
}

String _queryStringById(int Function(int, ffi.Pointer<ffi.Char>, int) fn, int id) {
  final len = fn(id, ffi.nullptr, 0);
  if (len <= 0) return '';
  final buf = calloc<ffi.Char>(len + 1);
  try {
    fn(id, buf, len + 1);
    return buf.cast<Utf8>().toDartString();
  } finally {
    calloc.free(buf);
  }
}

Uint8List? _copyNativeBytes(ffi.Pointer<ffi.Uint8> ptr, int length) {
  if (ptr == ffi.nullptr || length <= 0) return null;
  return Uint8List.fromList(ptr.asTypedList(length));
}

ffi.Pointer<ffi.Uint8> _allocNativeBytes(Uint8List bytes) {
  final ptr = calloc<ffi.Uint8>(bytes.length);
  ptr.asTypedList(bytes.length).setAll(0, bytes);
  return ptr;
}

SrTaskResult _decodeTaskResult(sr_task_result_t raw) {
  return SrTaskResult(
    data: _copyNativeBytes(raw.data, raw.data_size),
    format: _readFixedCharArray(raw.format, 16),
    inFormat: _readFixedCharArray(raw.in_format, 16),
    inWidth: raw.in_width,
    inHeight: raw.in_height,
    outWidth: raw.out_width,
    outHeight: raw.out_height,
    bitDepth: raw.bit_depth,
    channels: raw.channels,
    modelIndex: raw.model_index,
    requestedModelIndex: raw.requested_model_index,
    isAnimated: raw.is_animated != 0,
    backId: raw.back_id,
    tick: raw.tick,
    decodeTick: raw.decode_tick,
    procTick: raw.proc_tick,
    encodeTick: raw.encode_tick,
    isSuccess: raw.is_success != 0,
    errorCode: _readFixedCharArray(raw.error_code, 32),
    errorMessage: _readCString(raw.error_message),
  );
}

/// Synchronous direct FFI wrapper over `sr_vulkan_c`.
///
/// For Flutter UI apps, prefer [SrVulkanWorker] so heavy inference and image
/// decoding run on a dedicated background Isolate without blocking frame rendering.
class SrVulkanNative {
  SrVulkanNative({String? libraryPath, ffi.DynamicLibrary? library})
      : _bindings = SrVulkanBindings(
          library ?? openSrVulkanLibrary(libraryPath: libraryPath),
        ) {
    final abi = _bindings.sr_c_abi_version();
    if (abi != SR_ABI_VERSION) {
      throw StateError(
        'sr_vulkan_c ABI mismatch: native=$abi expected=$SR_ABI_VERSION',
      );
    }
  }

  final SrVulkanBindings _bindings;

  int get abiVersion => _bindings.sr_c_abi_version();
  String get version => _readCString(_bindings.sr_c_get_version());
  int get features => _bindings.sr_c_get_features();
  bool hasFeature(int flag) => (features & flag) != 0;

  // -------------------------------------------------------------------------
  // Lifecycle & hardware queries
  // -------------------------------------------------------------------------
  int init() => _bindings.sr_c_init();
  int setThreadNum(int decodeNum, int procNum, int encodeNum) =>
      _bindings.sr_c_set_thread_num(decodeNum, procNum, encodeNum);
  int initSet({int gpuId = 0, int cpuNum = 0}) =>
      _bindings.sr_c_init_set(gpuId, cpuNum);
  int stop({bool wait = true}) => _bindings.sr_c_stop(wait ? 1 : 0);
  int clear() => _bindings.sr_c_clear();
  SrLifecycleState get lifecycleState =>
      SrLifecycleState.fromValue(_bindings.sr_c_get_lifecycle_state());
  int setDebug(bool enabled) => _bindings.sr_c_set_debug(enabled ? 1 : 0);
  String get lastError => _queryString(_bindings.sr_c_get_last_error);

  int get gpuCount => _bindings.sr_c_get_gpu_count();
  List<String> get gpuNames {
    final n = gpuCount;
    if (n <= 0) return const [];
    return List<String>.generate(
      n,
      (i) => _queryStringById(_bindings.sr_c_get_gpu_name, i),
    );
  }

  int gpuCoreNum(int gpuId) => _bindings.sr_c_get_gpu_core_num(gpuId);
  int get cpuCoreNum => _bindings.sr_c_get_cpu_core_num();

  // -------------------------------------------------------------------------
  // Global codec & queue settings
  // -------------------------------------------------------------------------
  int setWebpQuality(int q) => _bindings.sr_c_set_webp_quality(q);
  int setAvifQuality(int q) => _bindings.sr_c_set_avif_quality(q);
  int setAvifSpeed(int speed) => _bindings.sr_c_set_avif_speed(speed);
  int setJpegQuality(int q) => _bindings.sr_c_set_jpeg_quality(q);
  int setJxlQuality(int q) => _bindings.sr_c_set_jxl_quality(q);
  int setGifQuality(int q) => _bindings.sr_c_set_gif_quality(q);
  int setAutoTransform(bool enabled) =>
      _bindings.sr_c_set_auto_transform(enabled ? 1 : 0);
  int setRealcuganSyncgap(int syncgap) =>
      _bindings.sr_c_set_realcugan_syncgap(syncgap);
  int setMaxDecodePixels(int maxPixels) =>
      _bindings.sr_c_set_max_decode_pixels(maxPixels);
  int get maxDecodePixels => _bindings.sr_c_get_max_decode_pixels();
  int setModelCacheSize(int maxCache) =>
      _bindings.sr_c_set_model_cache_size(maxCache);
  int get modelCacheSize => _bindings.sr_c_get_model_cache_size();
  int setQueueLimits({int maxTasks = 0, int maxBytes = 0}) =>
      _bindings.sr_c_set_queue_limits(maxTasks, maxBytes);

  SrQueueLimits get queueLimits {
    final out = calloc<sr_queue_limits_t>();
    try {
      _bindings.sr_c_get_queue_limits(out);
      final r = out.ref;
      return SrQueueLimits(
        maxTasks: r.max_tasks,
        maxBytes: r.max_bytes,
        inflightTasks: r.inflight_tasks,
        inflightBytes: r.inflight_bytes,
      );
    } finally {
      calloc.free(out);
    }
  }

  // -------------------------------------------------------------------------
  // Models
  // -------------------------------------------------------------------------
  int setModelPath(String utf8Path) {
    final p = utf8Path.toNativeUtf8();
    try {
      return _bindings.sr_c_set_model_path(p.cast());
    } finally {
      calloc.free(p);
    }
  }

  int registerModel({
    required String modelName,
    required String modelDir,
    required int scale,
    int prepadding = -1,
    SrEngine engine = SrEngine.realesrgan,
    int noise = -1,
    String fileName = '',
  }) {
    final pName = modelName.toNativeUtf8();
    final pDir = modelDir.toNativeUtf8();
    final pFile = fileName.isNotEmpty ? fileName.toNativeUtf8() : null;
    try {
      return _bindings.sr_c_register_model(
        pName.cast(),
        pDir.cast(),
        scale,
        prepadding,
        engine.value,
        noise,
        pFile == null ? ffi.nullptr : pFile.cast(),
      );
    } finally {
      calloc.free(pName);
      calloc.free(pDir);
      if (pFile != null) calloc.free(pFile);
    }
  }

  int unregisterModel(int modelIndex) =>
      _bindings.sr_c_unregister_model(modelIndex);

  String getModelName(int modelIndex) =>
      _queryStringById(_bindings.sr_c_get_model_name, modelIndex);

  int findModelByName(String modelName) {
    final p = modelName.toNativeUtf8();
    try {
      return _bindings.sr_c_find_model_by_name(p.cast());
    } finally {
      calloc.free(p);
    }
  }

  List<SrModelInfo> getModelList() {
    final listPtr = calloc<ffi.Pointer<sr_model_info_t>>();
    final countPtr = calloc<ffi.Size>();
    try {
      final rc = _bindings.sr_c_get_model_list(listPtr, countPtr);
      if (rc != SrStatus.ok || listPtr.value == ffi.nullptr) return const [];
      final base = listPtr.value;
      final count = countPtr.value;
      try {
        return List<SrModelInfo>.generate(count, (i) {
          final item = (base + i).ref;
          return SrModelInfo(
            index: item.index,
            ttaIndex: item.tta_index,
            name: _readCString(item.name),
            modelDir: _readCString(item.model_dir),
            fileName: _readCString(item.file_name),
            engine: SrEngine.fromValue(item.engine),
            scale: item.scale,
            noise: item.noise,
            prepadding: item.prepadding,
            isBuiltin: item.is_builtin != 0,
            isAutoRoute: item.is_auto_route != 0,
          );
        });
      } finally {
        _bindings.sr_c_model_list_free(base, count);
      }
    } finally {
      calloc.free(listPtr);
      calloc.free(countPtr);
    }
  }

  // -------------------------------------------------------------------------
  // Stateless CPU codecs (no init required)
  // -------------------------------------------------------------------------
  SrProbeResult probe(Uint8List data, {bool? autoTransform}) {
    final inBuf = _allocNativeBytes(data);
    final out = calloc<sr_probe_result_t>();
    try {
      final override = autoTransform == null ? -1 : (autoTransform ? 1 : 0);
      _bindings.sr_c_probe(inBuf, data.length, override, out);
      final r = out.ref;
      return SrProbeResult(
        format: _readFixedCharArray(r.format, 16),
        width: r.width,
        height: r.height,
        origWidth: r.orig_width,
        origHeight: r.orig_height,
        isAnimated: r.is_animated != 0,
        frameCount: r.frame_count,
        hasAlpha: r.has_alpha != 0,
        bitDepth: r.bit_depth,
        loopCount: r.loop_count,
        orientation: r.orientation,
        hasDisposePrev: r.has_dispose_prev != 0,
        isSuccess: r.is_success != 0,
        errorCode: _readFixedCharArray(r.error_code, 32),
        errorMessage: _readCString(r.error_message),
      );
    } finally {
      _bindings.sr_c_probe_result_free(out);
      calloc.free(out);
      calloc.free(inBuf);
    }
  }

  SrDecodeRawResult decodeRaw(
    Uint8List data, {
    int maxEdge = 0,
    int maxWidth = 0,
    int maxHeight = 0,
    bool? autoTransform,
    String pixelFormat = 'rgba',
    int bitDepth = 8,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pFmt = pixelFormat.toNativeUtf8();
    final out = calloc<sr_decode_raw_result_t>();
    try {
      final override = autoTransform == null ? -1 : (autoTransform ? 1 : 0);
      _bindings.sr_c_decode_raw(
        inBuf,
        data.length,
        maxEdge,
        maxWidth,
        maxHeight,
        override,
        pFmt.cast(),
        bitDepth,
        out,
      );
      final r = out.ref;
      return SrDecodeRawResult(
        data: _copyNativeBytes(r.data, r.data_size),
        width: r.width,
        height: r.height,
        channels: r.channels,
        pixelFormat: _readFixedCharArray(r.pixel_format, 16),
        origWidth: r.orig_width,
        origHeight: r.orig_height,
        bitDepth: r.bit_depth,
        outBitDepth: r.out_bit_depth,
        hasAlpha: r.has_alpha != 0,
        format: _readFixedCharArray(r.format, 16),
        isAnimated: r.is_animated != 0,
        isSuccess: r.is_success != 0,
        errorCode: _readFixedCharArray(r.error_code, 32),
        errorMessage: _readCString(r.error_message),
      );
    } finally {
      _bindings.sr_c_decode_raw_result_free(out);
      calloc.free(out);
      calloc.free(pFmt);
      calloc.free(inBuf);
    }
  }

  SrTaskResult convert(
    Uint8List data, {
    String format = '',
    int width = 0,
    int height = 0,
    bool? autoTransform,
    int? quality,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pFmt = format.toNativeUtf8();
    final out = calloc<sr_task_result_t>();
    try {
      final override = autoTransform == null ? -1 : (autoTransform ? 1 : 0);
      _bindings.sr_c_convert(
        inBuf,
        data.length,
        pFmt.cast(),
        width,
        height,
        override,
        quality ?? -1,
        out,
      );
      return _decodeTaskResult(out.ref);
    } finally {
      _bindings.sr_c_task_result_free(out);
      calloc.free(out);
      calloc.free(pFmt);
      calloc.free(inBuf);
    }
  }

  SrTaskResult convertSlices(
    Uint8List data, {
    List<int>? order,
    int reverseNum = 0,
    String axis = 'y',
    String format = '',
    int width = 0,
    int height = 0,
    bool? autoTransform = false,
    int? quality,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pAxis = axis.toNativeUtf8();
    final pFmt = format.toNativeUtf8();
    final out = calloc<sr_task_result_t>();
    ffi.Pointer<ffi.Int32> orderPtr = ffi.nullptr;
    try {
      final orderLen = order?.length ?? 0;
      if (order != null && order.isNotEmpty) {
        orderPtr = calloc<ffi.Int32>(order.length);
        for (var i = 0; i < order.length; i++) {
          orderPtr[i] = order[i];
        }
      }
      final override = autoTransform == null ? -1 : (autoTransform ? 1 : 0);
      _bindings.sr_c_convert_slices(
        inBuf,
        data.length,
        orderPtr,
        orderLen,
        reverseNum,
        pAxis.cast(),
        pFmt.cast(),
        width,
        height,
        override,
        quality ?? -1,
        out,
      );
      return _decodeTaskResult(out.ref);
    } finally {
      _bindings.sr_c_task_result_free(out);
      calloc.free(out);
      if (orderPtr != ffi.nullptr) calloc.free(orderPtr);
      calloc.free(pFmt);
      calloc.free(pAxis);
      calloc.free(inBuf);
    }
  }

  // -------------------------------------------------------------------------
  // Synchronous & asynchronous super-resolution
  // -------------------------------------------------------------------------
  SrTaskResult process(
    Uint8List data, {
    required int modelIndex,
    double scale = 2.0,
    int outWidth = 0,
    int outHeight = 0,
    String format = '',
    int tileSize = 0,
    int? quality,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pFmt = format.toNativeUtf8();
    final out = calloc<sr_task_result_t>();
    try {
      _bindings.sr_c_process(
        inBuf,
        data.length,
        modelIndex,
        pFmt.cast(),
        outWidth,
        outHeight,
        scale,
        tileSize,
        quality ?? -1,
        out,
      );
      return _decodeTaskResult(out.ref);
    } finally {
      _bindings.sr_c_task_result_free(out);
      calloc.free(out);
      calloc.free(pFmt);
      calloc.free(inBuf);
    }
  }

  SrTaskResult processRaw(
    Uint8List data, {
    required int width,
    required int height,
    required int channels,
    required int modelIndex,
    double scale = 2.0,
    int outWidth = 0,
    int outHeight = 0,
    int bitDepth = 8,
    int tileSize = 0,
  }) {
    final inBuf = _allocNativeBytes(data);
    final out = calloc<sr_task_result_t>();
    try {
      _bindings.sr_c_process_raw(
        inBuf,
        data.length,
        width,
        height,
        channels,
        bitDepth,
        modelIndex,
        outWidth,
        outHeight,
        scale,
        tileSize,
        out,
      );
      return _decodeTaskResult(out.ref);
    } finally {
      _bindings.sr_c_task_result_free(out);
      calloc.free(out);
      calloc.free(inBuf);
    }
  }

  int add(
    Uint8List data, {
    required int backId,
    required int modelIndex,
    double scale = 2.0,
    int outWidth = 0,
    int outHeight = 0,
    String format = '',
    int tileSize = 0,
    int? quality,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pFmt = format.toNativeUtf8();
    try {
      return _bindings.sr_c_add(
        inBuf,
        data.length,
        backId,
        modelIndex,
        pFmt.cast(),
        outWidth,
        outHeight,
        scale,
        tileSize,
        quality ?? -1,
      );
    } finally {
      calloc.free(pFmt);
      calloc.free(inBuf);
    }
  }

  SrTaskResult? load({bool nonBlocking = false}) {
    final out = calloc<sr_task_result_t>();
    try {
      final rc = _bindings.sr_c_load(out, nonBlocking ? 1 : 0);
      if (rc != SrStatus.ok) return null;
      return _decodeTaskResult(out.ref);
    } finally {
      _bindings.sr_c_task_result_free(out);
      calloc.free(out);
    }
  }

  int remove(List<int> backIds) {
    final ptr = calloc<ffi.Int32>(backIds.length);
    try {
      for (var i = 0; i < backIds.length; i++) {
        ptr[i] = backIds[i];
      }
      return _bindings.sr_c_remove(ptr, backIds.length);
    } finally {
      calloc.free(ptr);
    }
  }

  int removeWait(List<int> backIds) {
    final ptr = calloc<ffi.Int32>(backIds.length);
    try {
      for (var i = 0; i < backIds.length; i++) {
        ptr[i] = backIds[i];
      }
      return _bindings.sr_c_remove_wait(ptr, backIds.length);
    } finally {
      calloc.free(ptr);
    }
  }

  // -------------------------------------------------------------------------
  // Streaming animation decoder
  // -------------------------------------------------------------------------
  SrAnimDecoder openAnimDecoder(
    Uint8List data, {
    int maxEdge = 0,
    int maxWidth = 0,
    int maxHeight = 0,
    bool? autoTransform,
    String pixelFormat = 'rgba',
  }) {
    return SrAnimDecoder._(
      _bindings,
      data,
      maxEdge: maxEdge,
      maxWidth: maxWidth,
      maxHeight: maxHeight,
      autoTransform: autoTransform,
      pixelFormat: pixelFormat,
    );
  }

  // -------------------------------------------------------------------------
  // Optional HEIF plugin
  // -------------------------------------------------------------------------
  bool registerHeifLibrary(String utf8Path) {
    final p = utf8Path.toNativeUtf8();
    try {
      return _bindings.sr_c_register_heif_library(p.cast()) == SrStatus.ok;
    } finally {
      calloc.free(p);
    }
  }

  bool get hasHeifPlugin => _bindings.sr_c_has_heif_plugin() != 0;
  String get heifVersion => _queryString(_bindings.sr_c_get_heif_version);
}

/// Streaming animated image decoder with reusable native frame buffer.
///
/// Always call [dispose] when finished to release native resources promptly.
class SrAnimDecoder {
  SrAnimDecoder._(
    this._bindings,
    Uint8List data, {
    required int maxEdge,
    required int maxWidth,
    required int maxHeight,
    required bool? autoTransform,
    required String pixelFormat,
  }) {
    final inBuf = _allocNativeBytes(data);
    final pFmt = pixelFormat.toNativeUtf8();
    try {
      final override = autoTransform == null ? -1 : (autoTransform ? 1 : 0);
      _handle = _bindings.sr_c_anim_create(
        inBuf,
        data.length,
        maxEdge,
        maxWidth,
        maxHeight,
        override,
        pFmt.cast(),
      );
    } finally {
      calloc.free(pFmt);
      calloc.free(inBuf);
    }
  }

  final SrVulkanBindings _bindings;
  ffi.Pointer<sr_anim_decoder_s> _handle = ffi.nullptr;
  ffi.Pointer<ffi.Uint8> _reusableBuf = ffi.nullptr;
  int _reusableCap = 0;

  bool get isDisposed => _handle == ffi.nullptr;

  SrAnimSnapshot get snapshot {
    if (_handle == ffi.nullptr) {
      return const SrAnimSnapshot(
        isValid: false,
        format: '',
        width: 0,
        height: 0,
        origWidth: 0,
        origHeight: 0,
        isAnimated: false,
        frameCount: 0,
        loopCount: 0,
        errorCode: 'invalid_arg',
        errorMessage: 'decoder disposed',
      );
    }
    final out = calloc<sr_anim_snapshot_t>();
    try {
      _bindings.sr_c_anim_get_snapshot(_handle, out);
      final r = out.ref;
      return SrAnimSnapshot(
        isValid: r.is_valid != 0,
        format: _readFixedCharArray(r.format, 16),
        width: r.width,
        height: r.height,
        origWidth: r.orig_width,
        origHeight: r.orig_height,
        isAnimated: r.is_animated != 0,
        frameCount: r.frame_count,
        loopCount: r.loop_count,
        errorCode: _readFixedCharArray(r.error_code, 32),
        errorMessage: _readCString(r.error_message),
      );
    } finally {
      _bindings.sr_c_anim_snapshot_free(out);
      calloc.free(out);
    }
  }

  int get expectedOutBytes =>
      _handle == ffi.nullptr ? 0 : _bindings.sr_c_anim_expected_out_bytes(_handle);

  /// Decodes the next frame, reusing an internal native buffer to minimize allocations.
  SrAnimFrame nextFrame() {
    if (_handle == ffi.nullptr) {
      return const SrAnimFrame(
        status: SrAnimFrameStatus.eof,
        pixels: null,
        width: 0,
        height: 0,
        channels: 0,
        pixelFormat: '',
        durationMs: 0,
        frameIndex: 0,
        errorCode: 'ok',
        errorMessage: '',
      );
    }
    final needed = _bindings.sr_c_anim_expected_out_bytes(_handle);
    if (needed > _reusableCap) {
      if (_reusableBuf != ffi.nullptr) calloc.free(_reusableBuf);
      _reusableBuf = calloc<ffi.Uint8>(needed);
      _reusableCap = needed;
    }
    final out = calloc<sr_anim_frame_t>();
    try {
      if (_reusableBuf != ffi.nullptr && _reusableCap > 0) {
        _bindings.sr_c_anim_next_frame_into(
            _handle, _reusableBuf, _reusableCap, out);
      } else {
        _bindings.sr_c_anim_next_frame(_handle, out);
      }
      final r = out.ref;
      return SrAnimFrame(
        status: SrAnimFrameStatus.fromValue(r.status),
        pixels: _copyNativeBytes(r.pixels, r.pixels_size),
        width: r.width,
        height: r.height,
        channels: r.channels,
        pixelFormat: _readFixedCharArray(r.pixel_format, 16),
        durationMs: r.duration_ms,
        frameIndex: r.frame_index,
        errorCode: _readFixedCharArray(r.error_code, 32),
        errorMessage: _readCString(r.error_message),
      );
    } finally {
      _bindings.sr_c_anim_frame_free(out);
      calloc.free(out);
    }
  }

  bool setTargetSize({int maxWidth = 0, int maxHeight = 0, int maxEdge = 0}) {
    if (_handle == ffi.nullptr) return false;
    return _bindings.sr_c_anim_set_target_size(
            _handle, maxWidth, maxHeight, maxEdge) ==
        SrStatus.ok;
  }

  bool reset() {
    if (_handle == ffi.nullptr) return false;
    return _bindings.sr_c_anim_reset(_handle) == SrStatus.ok;
  }

  void close() {
    if (_handle != ffi.nullptr) {
      _bindings.sr_c_anim_close(_handle);
    }
  }

  void dispose() {
    if (_reusableBuf != ffi.nullptr) {
      calloc.free(_reusableBuf);
      _reusableBuf = ffi.nullptr;
      _reusableCap = 0;
    }
    if (_handle != ffi.nullptr) {
      _bindings.sr_c_anim_destroy(_handle);
      _handle = ffi.nullptr;
    }
  }
}
