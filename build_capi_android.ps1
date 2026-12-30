<#
.SYNOPSIS
    Cross-compile standalone libsr_vulkan_c.so for Android (Flutter FFI / C++ NDK) from Windows.
    Zero Python dependency; includes Android 15+ 16 KB ELF page alignment.

.EXAMPLE
    .\build_capi_android.ps1 -AndroidNdk "C:\Android\Sdk\ndk\26.1.10909125" -Abi arm64-v8a -CodecProfile STANDARD -CopyToFlutter
#>
param(
    [string]$AndroidNdk = $(if ($Env:ANDROID_NDK_HOME) { $Env:ANDROID_NDK_HOME } elseif ($Env:ANDROID_NDK_ROOT) { $Env:ANDROID_NDK_ROOT } else { $Env:ANDROID_NDK }),
    [ValidateSet("arm64-v8a", "armeabi-v7a", "x86_64", "x86")]
    [string]$Abi = "arm64-v8a",
    [int]$ApiLevel = 24,
    [ValidateSet("c++_static", "c++_shared")]
    [string]$Stl = "c++_static",
    [ValidateSet("BOTH", "STANDARD", "FULL", "MOBILE")]
    [string]$CodecProfile = "BOTH",
    [bool]$EnableHeifPlugin = $true,
    [string]$NinjaPath = "",
    [switch]$CopyToFlutter,
    [int]$Jobs = [Environment]::ProcessorCount
)

$ErrorActionPreference = "Stop"

if (-not $AndroidNdk -or -not (Test-Path $AndroidNdk)) {
    throw "Android NDK not found. Pass -AndroidNdk <path> or set ANDROID_NDK_HOME / ANDROID_NDK_ROOT."
}
$AndroidNdk = (Resolve-Path $AndroidNdk).Path
$toolchainFile = Join-Path $AndroidNdk "build\cmake\android.toolchain.cmake"
if (-not (Test-Path $toolchainFile)) {
    throw "android.toolchain.cmake not found at: $toolchainFile"
}

. "$PSScriptRoot\tools\capi_build.ps1"

$profiles = @(Get-SrCodecProfiles $CodecProfile)
$heifFlag = if ($EnableHeifPlugin) { "ON" } else { "OFF" }
$cmakeArgs = @(
    "-G", "Ninja",
    "-S", (Join-Path $PSScriptRoot "src"),
    "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile",
    "-DANDROID_ABI=$Abi",
    "-DANDROID_PLATFORM=android-$ApiLevel",
    "-DANDROID_STL=$Stl",
    "-DCMAKE_BUILD_TYPE=Release",
    "-DNCNN_VULKAN=ON",
    "-DNCNN_SIMPLEVK=ON",
    "-DNCNN_BUILD_TOOLS=OFF",
    "-DNCNN_BUILD_EXAMPLES=OFF",
    "-DVulkan_INCLUDE_DIR=$PSScriptRoot\VulkanSDK\Include",
    "-DSR_BUILD_PYTHON=OFF",
    "-DSR_BUILD_CAPI=ON",
    "-DSR_CAPI_SHARED=ON",
    "-DSR_BUILD_CAPI_TESTS=OFF",
    "-DSR_ENABLE_HEIF_PLUGIN=$heifFlag"
)
if ($NinjaPath -ne "") {
    $cmakeArgs += "-DCMAKE_MAKE_PROGRAM=$NinjaPath"
}

foreach ($profile in $profiles) {
    $bdir = Join-Path $PSScriptRoot "build_capi_android_$Abi\$profile"
    Invoke-SrCMake @cmakeArgs -B $bdir "-DSR_CODEC_PROFILE=$($profile.ToUpperInvariant())"
    Invoke-SrCMake --build $bdir --config Release -j $Jobs
    Invoke-SrCMake "-DPLATFORM=android-$Abi" -P "$bdir\package_capi.cmake"

    # Flutter loads one library per ABI. BOTH selects Standard for the app.
    if ($CopyToFlutter -and $profile -eq $profiles[0]) {
        $destDir = Join-Path $PSScriptRoot "packages\sr_vulkan_flutter\android\src\main\jniLibs\$Abi"
        New-Item -ItemType Directory -Force -Path $destDir | Out-Null
        Copy-Item -Force -LiteralPath "$bdir\libsr_vulkan_c.so" -Destination $destDir
        Write-Host "Copied $profile to $destDir\libsr_vulkan_c.so"
    }
}
