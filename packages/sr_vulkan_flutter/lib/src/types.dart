import 'dart:typed_data';

/// Return status codes matching `sr_status_t` in `sr_vulkan_c.h`.
abstract final class SrStatus {
  static const int ok = 0;
  static const int errGeneric = -1;
  static const int errInvalidArg = -2;
  static const int errOom = -3;
  static const int errQueueFull = -4;
  static const int errNotInit = -5;
  static const int errUnsupported = -6;
  static const int errIo = -7;
  static const int errModel = -8;
  static const int errDeviceLost = -9;
  static const int errStopped = -10;
  static const int errWouldBlock = -11;
  static const int errInternal = -12;
}

/// Runtime lifecycle states matching `sr_lifecycle_state_t`.
enum SrLifecycleState {
  uninit(0),
  inited(1),
  ready(2),
  stopping(3);

  const SrLifecycleState(this.value);
  final int value;

  static SrLifecycleState fromValue(int v) {
    for (final s in values) {
      if (s.value == v) return s;
    }
    return SrLifecycleState.uninit;
  }
}

/// Super-resolution engine families matching `sr_engine_t`.
enum SrEngine {
  waifu2x(0),
  realcugan(1),
  realsr(2),
  realesrgan(3);

  const SrEngine(this.value);
  final int value;

  static SrEngine fromValue(int v) {
    for (final e in values) {
      if (e.value == v) return e;
    }
    return SrEngine.realesrgan;
  }
}

/// Build feature flags matching `sr_feature_flags_t`.
abstract final class SrFeature {
  static const int syncStop = 1 << 0;
  static const int avifDecode = 1 << 1;
  static const int avifEncode = 1 << 2;
  static const int jxl = 1 << 3;
  static const int tiff = 1 << 4;
  static const int openjpeg = 1 << 5;
  static const int heifPlugin = 1 << 6;
  static const int vulkan = 1 << 7;
}

/// Frame decode status matching `sr_anim_frame_status_t`.
enum SrAnimFrameStatus {
  ok(0),
  eof(1),
  error(2);

  const SrAnimFrameStatus(this.value);
  final int value;

  static SrAnimFrameStatus fromValue(int v) {
    for (final s in values) {
      if (s.value == v) return s;
    }
    return SrAnimFrameStatus.error;
  }
}

class SrTaskResult {
  const SrTaskResult({
    required this.data,
    required this.format,
    required this.inFormat,
    required this.inWidth,
    required this.inHeight,
    required this.outWidth,
    required this.outHeight,
    required this.bitDepth,
    required this.channels,
    required this.modelIndex,
    required this.requestedModelIndex,
    required this.isAnimated,
    required this.backId,
    required this.tick,
    required this.decodeTick,
    required this.procTick,
    required this.encodeTick,
    required this.isSuccess,
    required this.errorCode,
    required this.errorMessage,
  });

  final Uint8List? data;
  final String format;
  final String inFormat;
  final int inWidth;
  final int inHeight;
  final int outWidth;
  final int outHeight;
  final int bitDepth;
  final int channels;
  final int modelIndex;
  final int requestedModelIndex;
  final bool isAnimated;
  final int backId;
  final double tick;
  final double decodeTick;
  final double procTick;
  final double encodeTick;
  final bool isSuccess;
  final String errorCode;
  final String errorMessage;
}

class SrDecodeRawResult {
  const SrDecodeRawResult({
    required this.data,
    required this.width,
    required this.height,
    required this.channels,
    required this.pixelFormat,
    required this.origWidth,
    required this.origHeight,
    required this.bitDepth,
    required this.outBitDepth,
    required this.hasAlpha,
    required this.format,
    required this.isAnimated,
    required this.isSuccess,
    required this.errorCode,
    required this.errorMessage,
  });

  final Uint8List? data;
  final int width;
  final int height;
  final int channels;
  final String pixelFormat;
  final int origWidth;
  final int origHeight;
  final int bitDepth;
  final int outBitDepth;
  final bool hasAlpha;
  final String format;
  final bool isAnimated;
  final bool isSuccess;
  final String errorCode;
  final String errorMessage;
}

class SrProbeResult {
  const SrProbeResult({
    required this.format,
    required this.width,
    required this.height,
    required this.origWidth,
    required this.origHeight,
    required this.isAnimated,
    required this.frameCount,
    required this.hasAlpha,
    required this.bitDepth,
    required this.loopCount,
    required this.orientation,
    required this.hasDisposePrev,
    required this.isSuccess,
    required this.errorCode,
    required this.errorMessage,
  });

  final String format;
  final int width;
  final int height;
  final int origWidth;
  final int origHeight;
  final bool isAnimated;
  final int frameCount;
  final bool hasAlpha;
  final int bitDepth;
  final int loopCount;
  final int orientation;
  final bool hasDisposePrev;
  final bool isSuccess;
  final String errorCode;
  final String errorMessage;
}

class SrModelInfo {
  const SrModelInfo({
    required this.index,
    required this.ttaIndex,
    required this.name,
    required this.modelDir,
    required this.fileName,
    required this.engine,
    required this.scale,
    required this.noise,
    required this.prepadding,
    required this.isBuiltin,
    required this.isAutoRoute,
  });

  final int index;
  final int ttaIndex;
  final String name;
  final String modelDir;
  final String fileName;
  final SrEngine engine;
  final int scale;
  final int noise;
  final int prepadding;
  final bool isBuiltin;
  final bool isAutoRoute;
}

class SrQueueLimits {
  const SrQueueLimits({
    required this.maxTasks,
    required this.maxBytes,
    required this.inflightTasks,
    required this.inflightBytes,
  });

  final int maxTasks;
  final int maxBytes;
  final int inflightTasks;
  final int inflightBytes;
}

class SrAnimSnapshot {
  const SrAnimSnapshot({
    required this.isValid,
    required this.format,
    required this.width,
    required this.height,
    required this.origWidth,
    required this.origHeight,
    required this.isAnimated,
    required this.frameCount,
    required this.loopCount,
    required this.errorCode,
    required this.errorMessage,
  });

  final bool isValid;
  final String format;
  final int width;
  final int height;
  final int origWidth;
  final int origHeight;
  final bool isAnimated;
  final int frameCount;
  final int loopCount;
  final String errorCode;
  final String errorMessage;
}

class SrAnimFrame {
  const SrAnimFrame({
    required this.status,
    required this.pixels,
    required this.width,
    required this.height,
    required this.channels,
    required this.pixelFormat,
    required this.durationMs,
    required this.frameIndex,
    required this.errorCode,
    required this.errorMessage,
  });

  final SrAnimFrameStatus status;
  final Uint8List? pixels;
  final int width;
  final int height;
  final int channels;
  final String pixelFormat;
  final int durationMs;
  final int frameIndex;
  final String errorCode;
  final String errorMessage;

  bool get isOk => status == SrAnimFrameStatus.ok;
  bool get isEof => status == SrAnimFrameStatus.eof;
}
