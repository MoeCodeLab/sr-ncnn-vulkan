import 'dart:async';
import 'dart:typed_data';
import 'dart:ui' as ui;

import 'types.dart';

/// Converts raw 8-bit `rgba` or `bgra` pixels directly into a Flutter [ui.Image]
/// without intermediate PNG/WebP encoding.
Future<ui.Image> srPixelsToUiImage({
  required Uint8List pixels,
  required int width,
  required int height,
  String pixelFormat = 'rgba',
}) {
  final fmt = pixelFormat.toLowerCase();
  final ui.PixelFormat uiFmt;
  if (fmt == 'rgba') {
    uiFmt = ui.PixelFormat.rgba8888;
  } else if (fmt == 'bgra') {
    uiFmt = ui.PixelFormat.bgra8888;
  } else {
    throw ArgumentError.value(
      pixelFormat,
      'pixelFormat',
      'Flutter ui.decodeImageFromPixels requires 4-channel "rgba" or "bgra".',
    );
  }
  final completer = Completer<ui.Image>();
  ui.decodeImageFromPixels(
    pixels,
    width,
    height,
    uiFmt,
    completer.complete,
    rowBytes: width * 4,
  );
  return completer.future;
}

/// Converts a successful 8-bit `rgba`/`bgra` [SrDecodeRawResult] to [ui.Image].
Future<ui.Image> srDecodeRawResultToUiImage(SrDecodeRawResult result) {
  if (!result.isSuccess || result.data == null) {
    throw StateError(
      'Cannot build ui.Image from failed decodeRaw: '
      '${result.errorCode} (${result.errorMessage})',
    );
  }
  if (result.outBitDepth != 8) {
    throw StateError(
      'Expected 8-bit pixels for ui.Image, got ${result.outBitDepth}-bit.',
    );
  }
  return srPixelsToUiImage(
    pixels: result.data!,
    width: result.width,
    height: result.height,
    pixelFormat: result.pixelFormat,
  );
}

/// Converts a successful [SrAnimFrame] (`rgba`/`bgra`) to [ui.Image].
Future<ui.Image> srAnimFrameToUiImage(SrAnimFrame frame) {
  if (!frame.isOk || frame.pixels == null) {
    throw StateError(
      'Cannot build ui.Image from anim frame status=${frame.status}: '
      '${frame.errorCode} (${frame.errorMessage})',
    );
  }
  return srPixelsToUiImage(
    pixels: frame.pixels!,
    width: frame.width,
    height: frame.height,
    pixelFormat: frame.pixelFormat,
  );
}
