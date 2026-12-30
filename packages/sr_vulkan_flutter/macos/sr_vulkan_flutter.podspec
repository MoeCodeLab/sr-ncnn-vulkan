Pod::Spec.new do |s|
  s.name             = 'sr_vulkan_flutter'
  s.version          = '3.3.0'
  s.summary          = 'Flutter FFI plugin for sr-vulkan super-resolution and image codecs.'
  s.homepage         = 'https://github.com/moecodelab/sr-ncnn-vulkan'
  s.license          = { :type => 'BSD-3-Clause', :file => '../LICENSE' }
  s.author           = { 'tonquer, mengnitj' => 'mengnitj@gmail.com' }
  s.source           = { :path => '.' }

  s.platform         = :osx, '11.0'
  s.dependency 'FlutterMacOS'

  # Place Universal2 libsr_vulkan_c.dylib produced by `build_capi_mac.sh` under macos/Frameworks/
  heif = %w[Frameworks/libheif.1.dylib Frameworks/libde265.0.dylib].select do |path|
    File.file?(File.join(__dir__, path))
  end
  raise 'HEIF requires both libheif.1.dylib and libde265.0.dylib' if heif.size == 1
  s.vendored_libraries = ['Frameworks/libsr_vulkan_c.dylib'] + heif
  s.frameworks = 'Metal', 'QuartzCore', 'CoreGraphics', 'Cocoa', 'IOKit', 'IOSurface', 'Foundation', 'CoreFoundation'
  s.libraries = 'c++'
end
