Pod::Spec.new do |s|
  s.name             = 'sr_vulkan_flutter'
  s.version          = '3.3.0'
  s.summary          = 'Flutter FFI plugin for sr-vulkan super-resolution and image codecs (iOS + MoltenVK).'
  s.homepage         = 'https://github.com/moecodelab/sr-ncnn-vulkan'
  s.license          = { :type => 'BSD-3-Clause', :file => '../LICENSE' }
  s.author           = { 'tonquer, mengnitj' => 'mengnitj@gmail.com' }
  s.source           = { :path => '.' }

  s.platform         = :ios, '13.0'
  s.dependency 'Flutter'

  # Place sr_vulkan_c.xcframework built via `build_capi_ios.sh` under ios/Frameworks/
  heif = %w[Frameworks/heif.xcframework Frameworks/de265.xcframework].select do |path|
    File.directory?(File.join(__dir__, path))
  end
  raise 'HEIF requires both heif.xcframework and de265.xcframework' if heif.size == 1
  s.vendored_frameworks = ['Frameworks/sr_vulkan_c.xcframework'] + heif
  s.frameworks = 'Metal', 'QuartzCore', 'CoreGraphics', 'UIKit', 'IOSurface', 'Foundation', 'CoreFoundation'
  s.libraries = 'c++'

  # Prevent the linker from dead-stripping C symbols looked up via DynamicLibrary.process()
  s.user_target_xcconfig = {
    'OTHER_LDFLAGS' => '$(inherited) -ObjC -Wl,-u,_sr_c_get_features'
  }
end
