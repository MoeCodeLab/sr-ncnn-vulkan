# `sr_vulkan_flutter`

Cross-platform Flutter FFI plugin for [`sr-vulkan`](../../README.md): Vulkan / MoltenVK / CPU super-resolution (Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN) and multi-format image / animation codecs.

## 1. Quick Start (Worker Isolate — Recommended for Flutter UI)

All heavy decoding and super-resolution runs inside a dedicated background `Isolate` with `TransferableTypedData` so your Flutter UI stays smooth at 60/120 fps.

```dart
import 'dart:typed_data';
import 'package:sr_vulkan_flutter/sr_vulkan_flutter.dart';

Future<void> runExample(Uint8List imageBytes, String modelsDir) async {
  final worker = await SrVulkanWorker.spawn();
  try {
    // 1. Stateless header probe & raw RGBA decode (no GPU init required)
    final meta = await worker.probe(imageBytes);
    final raw = await worker.decodeRaw(imageBytes, maxEdge: 1024, pixelFormat: 'rgba');
    final previewUiImage = await srDecodeRawResultToUiImage(raw);

    // 2. Super-resolution (auto-falls back to CPU when no Vulkan GPU is available)
    await worker.start(gpuId: 0, modelPath: modelsDir);
    final upscaled = await worker.process(
      imageBytes,
      modelIndex: SrModel.WAIFU2X_CUNET_UP2X,
      scale: 2.0,
      format: 'webp',
    );
    previewUiImage.dispose();
  } finally {
    await worker.dispose();
  }
}
```

## 2. Building Native Libraries per Platform

The `build_capi_*` scripts build both variants of `sr_vulkan_c` without Python and write separate `-standard.zip` and `-full.zip` SDKs to `dist/capi/`. Choose **one** library per architecture. Both expose the same C ABI and Dart API.

| Variant | Image support |
| --- | --- |
| **Standard** | JPEG, PNG/APNG, WebP, GIF, BMP, ICO, TGA and read-only CUR, PNM and PSD |
| **Full** | Standard plus JPEG XL, AVIF decoding and encoding, TIFF and JPEG 2000 (JP2/J2K) |

Both retain all four SR engines, GPU and CPU modes, raw pixels and ICC-to-sRGB conversion. HEIF/HEIC decoding needs a separate plugin on platforms that enable it.

| Platform | Command (from repo root) | Output Location for Plugin |
| :--- | :--- | :--- |
| **Windows** | `.\build_capi_win.ps1` | Use `windows/prebuilt/` for x64, `windows/prebuilt/arm64/` for ARM64, or use auto-detection |
| **Linux** | `bash build_capi_linux.sh` | Copy the SO from `lib/` to `linux/prebuilt/libsr_vulkan_c.so`, or use auto-detection |
| **macOS (Universal2)** | `./build_capi_mac.sh` | `macos/Frameworks/libsr_vulkan_c.dylib` |
| **Android (NDK, 16 KB aligned)** | `.\build_capi_android.ps1 -AndroidNdk <NDK> -CopyToFlutter` (or `./build_capi_android.sh`) | `android/src/main/jniLibs/<abi>/libsr_vulkan_c.so` |
| **iOS (MoltenVK XCFramework)** | `MOLTENVK_XCFRAMEWORK=<path> ./build_capi_ios.sh` | `ios/Frameworks/sr_vulkan_c.xcframework` |

For one variant, pass `-CodecProfile STANDARD` or `-CodecProfile FULL` in PowerShell, or use `SR_CODEC_PROFILE=STANDARD` or `SR_CODEC_PROFILE=FULL` in Bash. `MOBILE` remains an alias for `STANDARD`.

- **Windows ARM64** builds use `.\build_capi_win.ps1 -Arch arm64`. Match the CPU architecture of the Flutter app. Use `-Arch all` to build both x64 and ARM64.
- **Windows and Linux** use the explicitly configured library or the plugin's `prebuilt/` file first. Otherwise the plugin looks in the matching build directory and falls back to a source build. The default is Standard. Set `SR_CODEC_PROFILE` to `FULL` in the host CMake project before including the plugin to auto-select Full.
- **Android** copies only Standard when both are built with `-CopyToFlutter` or with `FLUTTER_JNILIBS_DIR` set. To copy Full, run `.\build_capi_android.ps1 -AndroidNdk <NDK> -CodecProfile FULL -CopyToFlutter`. Use the same variant for every ABI.
- **macOS and iOS** use the dylib or XCFramework from the chosen archive. Copy it into the platform's `Frameworks/` directory shown above.

Check the loaded library before showing optional output formats.

```dart
final features = await worker.getFeatures();
final canEncodeAvif = (features & SrFeature.avifEncode) != 0;
```

### Optional HEIF / HEIC decoding

Both variants can use the same [HEIF plugin](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif). Build the matching native runtime with its `build_capi_*` script and extract the ZIP from `dist/capi/`. Copy the two entries under `lib/` together. Keep the included notices with your distribution.

| Platform | Files | Destination in this plugin |
| --- | --- | --- |
| Windows | `heif.dll`, `libde265.dll` | `windows/prebuilt/` (x64) or `windows/prebuilt/arm64/` (ARM64) |
| Linux | `libheif.so.1`, `libde265.so.0` | `linux/prebuilt/` |
| macOS | `libheif.1.dylib`, `libde265.0.dylib` | `macos/Frameworks/` |
| Android | `libheif.so`, `libde265.so` | `android/src/main/jniLibs/<abi>/` for each ABI |
| iOS | `heif.xcframework`, `de265.xcframework` | `ios/Frameworks/` |

Rebuild the app after adding files. On Apple platforms refresh CocoaPods and ensure the app embeds and signs both dynamic libraries. Rebuild older Android and iOS core binaries with `SR_ENABLE_HEIF_PLUGIN=ON` if necessary. The current scripts enable the loader by default. The `SrFeature.heifPlugin` flag reports whether the loader was built. Use the worker to check the actual runtime.

```dart
final available = await worker.hasHeifPlugin();
if (available) {
  final version = await worker.getHeifVersion();
  debugPrint('libheif $version');
}
```

For an explicit path, call `await worker.registerHeifLibrary(path)` before decoding. On iOS use frameworks signed and embedded with the application. HEIF and HEIC are input formats only.

## 3. Regenerating FFI Bindings & Model Constants

Whenever `include/sr_vulkan_c.h` or `src/sr_model.cpp` changes:

```bash
# 1. Regenerate C and Dart built-in model constants (and verify parity with Python enum.py)
python tools/gen_model_headers.py

# 2. Regenerate dart:ffi bindings from include/sr_vulkan_c.h
cd packages/sr_vulkan_flutter
dart run ffigen --config ffigen.yaml
```
