import 'dart:ffi' as ffi;
import 'dart:io' show Platform;

const String _libBaseName = 'sr_vulkan_c';

/// Loads the native `sr_vulkan_c` library for the current platform.
///
/// Pass [libraryPath] to override automatic platform resolution (useful for
/// desktop tests, custom bundle locations, or prebuilt staging directories).
ffi.DynamicLibrary openSrVulkanLibrary({String? libraryPath}) {
  if (libraryPath != null && libraryPath.isNotEmpty) {
    return ffi.DynamicLibrary.open(libraryPath);
  }
  if (Platform.isIOS) {
    // iOS statically links sr_vulkan_c.xcframework into the host app binary.
    return ffi.DynamicLibrary.process();
  }
  if (Platform.isMacOS) {
    try {
      return ffi.DynamicLibrary.open('lib$_libBaseName.dylib');
    } on ArgumentError {
      return ffi.DynamicLibrary.process();
    }
  }
  if (Platform.isWindows) {
    return ffi.DynamicLibrary.open('$_libBaseName.dll');
  }
  if (Platform.isAndroid || Platform.isLinux) {
    return ffi.DynamicLibrary.open('lib$_libBaseName.so');
  }
  throw UnsupportedError(
    'sr_vulkan_flutter does not support platform: ${Platform.operatingSystem}',
  );
}
