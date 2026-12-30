import 'dart:async';
import 'dart:isolate';
import 'dart:typed_data';

import 'sr_client.dart';
import 'types.dart';

class _WorkerInitMessage {
  const _WorkerInitMessage(this.sendPort, this.libraryPath);
  final SendPort sendPort;
  final String? libraryPath;
}

class _WorkerRequest {
  const _WorkerRequest(this.id, this.method, this.args);
  final int id;
  final String method;
  final Map<String, Object?> args;
}

class _WorkerResponse {
  const _WorkerResponse(this.id, {this.result, this.error});
  final int id;
  final Object? result;
  final String? error;
}

/// Persistent background Dart Isolate wrapper around [SrVulkanNative].
///
/// Keeps all Vulkan inference and multi-format image codecs completely off the
/// Flutter UI isolate and uses [TransferableTypedData] for zero-copy byte transfers.
class SrVulkanWorker {
  SrVulkanWorker._(this._isolate, this._workerPort, this._responsePort) {
    _responsePort.listen(_onMessage);
  }

  final Isolate _isolate;
  final SendPort _workerPort;
  final ReceivePort _responsePort;
  final Map<int, Completer<Object?>> _pending = {};
  int _nextId = 1;
  bool _disposed = false;

  /// Spawns the background Isolate and loads the native `sr_vulkan_c` library.
  static Future<SrVulkanWorker> spawn({String? libraryPath}) async {
    final initPort = ReceivePort();
    final isolate = await Isolate.spawn<_WorkerInitMessage>(
      _workerEntry,
      _WorkerInitMessage(initPort.sendPort, libraryPath),
      debugName: 'sr_vulkan_worker',
    );

    final firstMsg = await initPort.first;
    initPort.close();
    if (firstMsg is String) {
      isolate.kill(priority: Isolate.immediate);
      throw StateError('Failed to start SrVulkanWorker: $firstMsg');
    }

    final workerPort = firstMsg as SendPort;
    final responsePort = ReceivePort();
    workerPort.send(responsePort.sendPort);
    return SrVulkanWorker._(isolate, workerPort, responsePort);
  }

  void _onMessage(Object? message) {
    if (message is! _WorkerResponse) return;
    final completer = _pending.remove(message.id);
    if (completer == null) return;
    if (message.error != null) {
      completer.completeError(StateError(message.error!));
    } else {
      completer.complete(message.result);
    }
  }

  Future<T> _call<T>(String method, [Map<String, Object?> args = const {}]) {
    if (_disposed) {
      return Future<T>.error(StateError('SrVulkanWorker is already disposed'));
    }
    final id = _nextId++;
    final completer = Completer<Object?>();
    _pending[id] = completer;
    _workerPort.send(_WorkerRequest(id, method, args));
    return completer.future.then((v) => v as T);
  }

  Future<String> getVersion() => _call<String>('getVersion');
  Future<int> getFeatures() => _call<int>('getFeatures');
  Future<bool> hasHeifPlugin() => _call<bool>('hasHeifPlugin');
  Future<String> getHeifVersion() => _call<String>('getHeifVersion');
  Future<bool> registerHeifLibrary(String path) =>
      _call<bool>('registerHeifLibrary', {'path': path});
  Future<String> getLastError() => _call<String>('getLastError');

  /// Initializes ncnn/Vulkan and configures compute device (default sync-only mode
  /// inside the worker isolate to avoid redundant thread pools).
  Future<int> start({
    int gpuId = 0,
    int cpuNum = 0,
    int decodeNum = 0,
    int procNum = 0,
    int encodeNum = 0,
    String? modelPath,
  }) =>
      _call<int>('start', {
        'gpuId': gpuId,
        'cpuNum': cpuNum,
        'decodeNum': decodeNum,
        'procNum': procNum,
        'encodeNum': encodeNum,
        'modelPath': modelPath,
      });

  Future<int> stop({bool wait = true}) => _call<int>('stop', {'wait': wait});

  Future<int> setModelPath(String path) =>
      _call<int>('setModelPath', {'path': path});

  Future<List<String>> getGpuNames() => _call<List<String>>('getGpuNames');
  Future<List<SrModelInfo>> getModelList() =>
      _call<List<SrModelInfo>>('getModelList');

  Future<SrProbeResult> probe(Uint8List data, {bool? autoTransform}) =>
      _call<SrProbeResult>('probe', {
        'data': TransferableTypedData.fromList([data]),
        'autoTransform': autoTransform,
      });

  Future<SrDecodeRawResult> decodeRaw(
    Uint8List data, {
    int maxEdge = 0,
    int maxWidth = 0,
    int maxHeight = 0,
    bool? autoTransform,
    String pixelFormat = 'rgba',
    int bitDepth = 8,
  }) async {
    final map = await _call<Map<String, Object?>>('decodeRaw', {
      'data': TransferableTypedData.fromList([data]),
      'maxEdge': maxEdge,
      'maxWidth': maxWidth,
      'maxHeight': maxHeight,
      'autoTransform': autoTransform,
      'pixelFormat': pixelFormat,
      'bitDepth': bitDepth,
    });
    final ttd = map['ttd'] as TransferableTypedData?;
    return SrDecodeRawResult(
      data: ttd?.materialize().asUint8List(),
      width: map['width']! as int,
      height: map['height']! as int,
      channels: map['channels']! as int,
      pixelFormat: map['pixelFormat']! as String,
      origWidth: map['origWidth']! as int,
      origHeight: map['origHeight']! as int,
      bitDepth: map['bitDepth']! as int,
      outBitDepth: map['outBitDepth']! as int,
      hasAlpha: map['hasAlpha']! as bool,
      format: map['format']! as String,
      isAnimated: map['isAnimated']! as bool,
      isSuccess: map['isSuccess']! as bool,
      errorCode: map['errorCode']! as String,
      errorMessage: map['errorMessage']! as String,
    );
  }

  Future<SrTaskResult> convert(
    Uint8List data, {
    String format = '',
    int width = 0,
    int height = 0,
    bool? autoTransform,
    int? quality,
  }) async {
    final map = await _call<Map<String, Object?>>('convert', {
      'data': TransferableTypedData.fromList([data]),
      'format': format,
      'width': width,
      'height': height,
      'autoTransform': autoTransform,
      'quality': quality,
    });
    return _unpackTaskResult(map);
  }

  Future<SrTaskResult> process(
    Uint8List data, {
    required int modelIndex,
    double scale = 2.0,
    int outWidth = 0,
    int outHeight = 0,
    String format = '',
    int tileSize = 0,
    int? quality,
  }) async {
    final map = await _call<Map<String, Object?>>('process', {
      'data': TransferableTypedData.fromList([data]),
      'modelIndex': modelIndex,
      'scale': scale,
      'outWidth': outWidth,
      'outHeight': outHeight,
      'format': format,
      'tileSize': tileSize,
      'quality': quality,
    });
    return _unpackTaskResult(map);
  }

  Future<SrTaskResult> processRaw(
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
  }) async {
    final map = await _call<Map<String, Object?>>('processRaw', {
      'data': TransferableTypedData.fromList([data]),
      'width': width,
      'height': height,
      'channels': channels,
      'modelIndex': modelIndex,
      'scale': scale,
      'outWidth': outWidth,
      'outHeight': outHeight,
      'bitDepth': bitDepth,
      'tileSize': tileSize,
    });
    return _unpackTaskResult(map);
  }

  /// Gracefully stops native resources and terminates the worker Isolate.
  Future<void> dispose() async {
    if (_disposed) return;
    try {
      await stop(wait: true);
      await _call<void>('shutdown');
    } catch (_) {
      // Best-effort cleanup during teardown
    } finally {
      _disposed = true;
      for (final c in _pending.values) {
        if (!c.isCompleted) {
          c.completeError(StateError('SrVulkanWorker disposed'));
        }
      }
      _pending.clear();
      _responsePort.close();
      _isolate.kill(priority: Isolate.beforeNextEvent);
    }
  }

  static SrTaskResult _unpackTaskResult(Map<String, Object?> map) {
    final ttd = map['ttd'] as TransferableTypedData?;
    return SrTaskResult(
      data: ttd?.materialize().asUint8List(),
      format: map['format']! as String,
      inFormat: map['inFormat']! as String,
      inWidth: map['inWidth']! as int,
      inHeight: map['inHeight']! as int,
      outWidth: map['outWidth']! as int,
      outHeight: map['outHeight']! as int,
      bitDepth: map['bitDepth']! as int,
      channels: map['channels']! as int,
      modelIndex: map['modelIndex']! as int,
      requestedModelIndex: map['requestedModelIndex']! as int,
      isAnimated: map['isAnimated']! as bool,
      backId: map['backId']! as int,
      tick: map['tick']! as double,
      decodeTick: map['decodeTick']! as double,
      procTick: map['procTick']! as double,
      encodeTick: map['encodeTick']! as double,
      isSuccess: map['isSuccess']! as bool,
      errorCode: map['errorCode']! as String,
      errorMessage: map['errorMessage']! as String,
    );
  }
}

Map<String, Object?> _packTaskResult(SrTaskResult r) {
  return {
    'ttd': r.data != null ? TransferableTypedData.fromList([r.data!]) : null,
    'format': r.format,
    'inFormat': r.inFormat,
    'inWidth': r.inWidth,
    'inHeight': r.inHeight,
    'outWidth': r.outWidth,
    'outHeight': r.outHeight,
    'bitDepth': r.bitDepth,
    'channels': r.channels,
    'modelIndex': r.modelIndex,
    'requestedModelIndex': r.requestedModelIndex,
    'isAnimated': r.isAnimated,
    'backId': r.backId,
    'tick': r.tick,
    'decodeTick': r.decodeTick,
    'procTick': r.procTick,
    'encodeTick': r.encodeTick,
    'isSuccess': r.isSuccess,
    'errorCode': r.errorCode,
    'errorMessage': r.errorMessage,
  };
}

void _workerEntry(_WorkerInitMessage initMsg) {
  SrVulkanNative sr;
  try {
    sr = SrVulkanNative(libraryPath: initMsg.libraryPath);
  } catch (e) {
    initMsg.sendPort.send(e.toString());
    return;
  }

  final commandPort = ReceivePort();
  initMsg.sendPort.send(commandPort.sendPort);

  SendPort? replyPort;
  commandPort.listen((Object? message) {
    if (message is SendPort) {
      replyPort = message;
      return;
    }
    if (message is! _WorkerRequest || replyPort == null) return;

    final req = message;
    try {
      Object? result;
      switch (req.method) {
        case 'getVersion':
          result = sr.version;
        case 'getFeatures':
          result = sr.features;
        case 'hasHeifPlugin':
          result = sr.hasHeifPlugin;
        case 'getHeifVersion':
          result = sr.heifVersion;
        case 'registerHeifLibrary':
          result = sr.registerHeifLibrary(req.args['path']! as String);
        case 'getLastError':
          result = sr.lastError;
        case 'getGpuNames':
          result = sr.gpuNames;
        case 'getModelList':
          result = sr.getModelList();
        case 'setModelPath':
          result = sr.setModelPath(req.args['path']! as String);
        case 'start':
          final modelPath = req.args['modelPath'] as String?;
          if (modelPath != null && modelPath.isNotEmpty) {
            sr.setModelPath(modelPath);
          }
          var gpuId = req.args['gpuId']! as int;
          final initRc = sr.init();
          if (initRc < 0 && gpuId >= 0) {
            gpuId = -1;
          }
          final decodeNum = req.args['decodeNum']! as int;
          final procNum = req.args['procNum']! as int;
          final encodeNum = req.args['encodeNum']! as int;
          sr.setThreadNum(decodeNum, procNum, encodeNum);
          result = sr.initSet(
            gpuId: gpuId,
            cpuNum: req.args['cpuNum']! as int,
          );
        case 'stop':
          result = sr.stop(wait: req.args['wait']! as bool);
        case 'probe':
          final bytes =
              (req.args['data']! as TransferableTypedData).materialize().asUint8List();
          result = sr.probe(
            bytes,
            autoTransform: req.args['autoTransform'] as bool?,
          );
        case 'decodeRaw':
          final bytes =
              (req.args['data']! as TransferableTypedData).materialize().asUint8List();
          final r = sr.decodeRaw(
            bytes,
            maxEdge: req.args['maxEdge']! as int,
            maxWidth: req.args['maxWidth']! as int,
            maxHeight: req.args['maxHeight']! as int,
            autoTransform: req.args['autoTransform'] as bool?,
            pixelFormat: req.args['pixelFormat']! as String,
            bitDepth: req.args['bitDepth']! as int,
          );
          result = {
            'ttd': r.data != null
                ? TransferableTypedData.fromList([r.data!])
                : null,
            'width': r.width,
            'height': r.height,
            'channels': r.channels,
            'pixelFormat': r.pixelFormat,
            'origWidth': r.origWidth,
            'origHeight': r.origHeight,
            'bitDepth': r.bitDepth,
            'outBitDepth': r.outBitDepth,
            'hasAlpha': r.hasAlpha,
            'format': r.format,
            'isAnimated': r.isAnimated,
            'isSuccess': r.isSuccess,
            'errorCode': r.errorCode,
            'errorMessage': r.errorMessage,
          };
        case 'convert':
          final bytes =
              (req.args['data']! as TransferableTypedData).materialize().asUint8List();
          final r = sr.convert(
            bytes,
            format: req.args['format']! as String,
            width: req.args['width']! as int,
            height: req.args['height']! as int,
            autoTransform: req.args['autoTransform'] as bool?,
            quality: req.args['quality'] as int?,
          );
          result = _packTaskResult(r);
        case 'process':
          final bytes =
              (req.args['data']! as TransferableTypedData).materialize().asUint8List();
          final r = sr.process(
            bytes,
            modelIndex: req.args['modelIndex']! as int,
            scale: req.args['scale']! as double,
            outWidth: req.args['outWidth']! as int,
            outHeight: req.args['outHeight']! as int,
            format: req.args['format']! as String,
            tileSize: req.args['tileSize']! as int,
            quality: req.args['quality'] as int?,
          );
          result = _packTaskResult(r);
        case 'processRaw':
          final bytes =
              (req.args['data']! as TransferableTypedData).materialize().asUint8List();
          final r = sr.processRaw(
            bytes,
            width: req.args['width']! as int,
            height: req.args['height']! as int,
            channels: req.args['channels']! as int,
            modelIndex: req.args['modelIndex']! as int,
            scale: req.args['scale']! as double,
            outWidth: req.args['outWidth']! as int,
            outHeight: req.args['outHeight']! as int,
            bitDepth: req.args['bitDepth']! as int,
            tileSize: req.args['tileSize']! as int,
          );
          result = _packTaskResult(r);
        case 'shutdown':
          replyPort!.send(_WorkerResponse(req.id));
          commandPort.close();
          return;
        default:
          replyPort!.send(
            _WorkerResponse(req.id, error: 'Unknown worker method: ${req.method}'),
          );
          return;
      }
      replyPort!.send(_WorkerResponse(req.id, result: result));
    } catch (e) {
      replyPort!.send(_WorkerResponse(req.id, error: e.toString()));
    }
  });
}
