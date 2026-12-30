param(
    [ValidateSet("BOTH", "STANDARD", "FULL", "MOBILE")]
    [string]$CodecProfile = "BOTH",
    [string]$BuildDir = "build_capi",
    [string]$InstallDir = "",
    [switch]$Static,
    [switch]$SkipTests,
    [int]$Jobs = [Environment]::ProcessorCount,
    [ValidateSet('x64','arm64','all')]
    [string]$Arch = 'x64'
)

$ErrorActionPreference = "Stop"

. "$PSScriptRoot\tools\capi_build.ps1"

$profiles = @(Get-SrCodecProfiles $CodecProfile)
$capiShared = if ($Static) { "OFF" } else { "ON" }
$buildTests = if ($SkipTests) { "OFF" } else { "ON" }

function Build-SrWindowsSdk([string]$Architecture, [string]$Profile, [string]$BuildRoot, [string]$InstallRoot) {
    $dir = Join-Path $BuildRoot $Profile
    $cmakeArgs = @(
        "-S", "$PSScriptRoot\src", "-B", $dir,
        "-DSR_BUILD_PYTHON=OFF",
        "-DSR_BUILD_CAPI=ON",
        "-DSR_CAPI_SHARED=$capiShared",
        "-DSR_BUILD_CAPI_TESTS=$buildTests",
        "-DSR_CODEC_PROFILE=$($Profile.ToUpperInvariant())"
    )
    $cmakeArgs += Get-SrWindowsOptions $Architecture
    Invoke-SrCMake @cmakeArgs
    Invoke-SrCMake --build $dir --config Release -j $Jobs
    if (-not $Static) {
        Assert-SrWindowsBinary "$dir\Release\sr_vulkan_c.dll" $Architecture
    }
    if (-not $SkipTests -and $Architecture -eq 'arm64' -and $env:PROCESSOR_ARCHITECTURE -ne 'ARM64') {
        Assert-SrWindowsBinary "$dir\Release\sr_test_capi.exe" $Architecture
        Assert-SrWindowsBinary "$dir\Release\sr_test_cpp_sdk.exe" $Architecture
        Write-Host "ARM64 C and C++ tests linked. Run CTest on Windows ARM64 for runtime coverage."
    } elseif (-not $SkipTests) {
        Push-Location -LiteralPath $dir
        try {
            ctest -C Release --output-on-failure
            if ($LASTEXITCODE -ne 0) { throw "CTest failed for $profile ($LASTEXITCODE)" }
        } finally {
            Pop-Location
        }
    }
    if ($InstallRoot) {
        $prefix = if ($profiles.Count -gt 1) { Join-Path $InstallRoot $Profile } else { $InstallRoot }
        Invoke-SrCMake --install $dir --config Release --component sr_sdk --prefix $prefix
    }
    Invoke-SrCMake "-DPLATFORM=windows-$Architecture" -P "$dir\package_capi.cmake"
}

foreach ($target in Get-SrWindowsArchitectures $Arch) {
    $buildRoot = if ($target -eq 'arm64') { Join-Path $BuildDir 'arm64' } else { $BuildDir }
    $installRoot = if ($InstallDir -and $Arch -eq 'all') { Join-Path $InstallDir $target } else { $InstallDir }
    foreach ($profile in $profiles) {
        Build-SrWindowsSdk $target $profile $buildRoot $installRoot
    }
}
