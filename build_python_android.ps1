<#
.SYNOPSIS
    Cross-compile sr_vulkan CPython extension (.so) for Android from Windows using Android NDK + Ninja.
    Designed for PySide6 / Qt for Python (pyside6-android-deploy / python-for-android) and other Android Python runtimes.

.EXAMPLE
    # Point directly to a python-for-android / buildozer python3 build directory (auto-detects Include, pyconfig.h, libpython3.x.so):
    .\build_python_android.ps1 -AndroidNdk "C:\Android\Sdk\ndk\26.1.10909125" `
        -PythonPrefix "D:\path\to\.buildozer\android\platform\build-arm64-v8a\build\other_builds\python3\arm64-v8a__ndk_target_24\python3"

.EXAMPLE
    # Or pass explicit header directories (semicolon-separated if Python.h and pyconfig.h are in different folders) and libpython:
    .\build_python_android.ps1 -AndroidNdk "C:\Android\Sdk\ndk\26.1.10909125" `
        -PythonIncludeDir "D:\android-py311\include\python3.11" `
        -PythonLibrary "D:\android-py311\lib\libpython3.11.so"
#>
param(
    [string]$AndroidNdk = $(if ($Env:ANDROID_NDK_HOME) { $Env:ANDROID_NDK_HOME } elseif ($Env:ANDROID_NDK_ROOT) { $Env:ANDROID_NDK_ROOT } else { $Env:ANDROID_NDK }),
    [ValidateSet("arm64-v8a", "armeabi-v7a", "x86_64", "x86")]
    [string]$Abi = "arm64-v8a",
    [int]$ApiLevel = 24,
    [ValidateSet("c++_shared", "c++_static")]
    [string]$Stl = "c++_shared",
    [string]$PythonPrefix = "",
    [string]$PythonIncludeDir = "",
    [string]$PythonLibrary = "",
    [string]$NinjaPath = "",
    [bool]$UseLimitedApi = $true,
    [bool]$EnableAvifEncode = $true,
    [bool]$EnableIpo = $false,
    [bool]$BuildWheel = $true,
    [string]$PlatName = "",
    [string]$PythonBin = "",
    [int]$Jobs = [Environment]::ProcessorCount,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$LIB_NAME = "sr-vulkan"
$TAG_NAME = "v3.3.0"
$PACKAGE_PREFIX = "$LIB_NAME-$TAG_NAME"
$PACKAGENAME = "$PACKAGE_PREFIX-android-$Abi"
$oldPath = (Get-Location).Path
$oldPathSlash = $oldPath.Replace('\', '/')

if (-not $AndroidNdk -or -not (Test-Path $AndroidNdk)) {
    throw "Android NDK not found. Pass -AndroidNdk <path> or set ANDROID_NDK_HOME / ANDROID_NDK_ROOT."
}
$AndroidNdk = (Resolve-Path $AndroidNdk).Path
$toolchainFile = Join-Path $AndroidNdk "build\cmake\android.toolchain.cmake"
if (-not (Test-Path $toolchainFile)) {
    throw "android.toolchain.cmake not found at: $toolchainFile"
}

if ($ApiLevel -lt 24) {
    Write-Warning "Android Vulkan requires API level >= 24 (current: $ApiLevel)."
}

# Auto-discover Android Python headers and libpython3.x.so from -PythonPrefix if provided
if ($PythonPrefix) {
    if (-not (Test-Path $PythonPrefix)) {
        throw "PythonPrefix path not found: $PythonPrefix"
    }
    $resolvedPrefix = (Resolve-Path $PythonPrefix).Path
    if (-not $PythonIncludeDir) {
        $incCandidates = @()
        # Layout 1: standard installed prefix (<prefix>/include/python3.x)
        $stdInc = Get-ChildItem -Path (Join-Path $resolvedPrefix "include") -Directory -Filter "python3.*" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($stdInc -and (Test-Path (Join-Path $stdInc.FullName "Python.h"))) {
            $incCandidates += $stdInc.FullName
        }
        # Layout 2: python-for-android / buildozer source+build tree (<prefix>/Include + <prefix>/android-build)
        $p4aInc = Join-Path $resolvedPrefix "Include"
        $p4aBuild = Join-Path $resolvedPrefix "android-build"
        if ((Test-Path (Join-Path $p4aInc "Python.h"))) {
            $incCandidates += $p4aInc
            if (Test-Path (Join-Path $p4aBuild "pyconfig.h")) {
                $incCandidates += $p4aBuild
            }
        }
        if ($incCandidates.Count -gt 0) {
            $PythonIncludeDir = ($incCandidates -join ";")
        }
    }
    if (-not $PythonLibrary) {
        $libMatch = Get-ChildItem -Path $resolvedPrefix -Recurse -File -Filter "libpython3.*.so" -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^libpython3\.\d+[a-z]*\.so$' } |
            Select-Object -First 1
        if ($libMatch) {
            $PythonLibrary = $libMatch.FullName
        }
    }
}

if (-not $PythonIncludeDir) {
    throw "Android Python headers are required. Pass -PythonIncludeDir <dir(s)> (must contain Python.h and pyconfig.h) or -PythonPrefix <dir>."
}

# Validate header paths and convert to CMake forward-slash semicolon list
$includeList = @()
foreach ($dir in ($PythonIncludeDir -split ';')) {
    $trimmed = $dir.Trim()
    if (-not $trimmed) { continue }
    if (-not (Test-Path $trimmed)) {
        throw "Python include directory does not exist: $trimmed"
    }
    $includeList += (Resolve-Path $trimmed).Path.Replace('\', '/')
}
$cmakePythonIncludes = $includeList -join ";"

$cmakePythonLibrary = ""
if ($PythonLibrary) {
    if (-not (Test-Path $PythonLibrary)) {
        throw "PythonLibrary file not found: $PythonLibrary"
    }
    $cmakePythonLibrary = (Resolve-Path $PythonLibrary).Path.Replace('\', '/')
} else {
    Write-Warning "PythonLibrary not specified. Linking with --unresolved-symbols=ignore-all; for PySide6/python-for-android, passing -PythonLibrary <path/to/libpython3.x.so> is strongly recommended."
}

# Locate CMake
$cmakeExe = (Get-Command cmake -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (-not $cmakeExe) {
    $sdkCmake = Get-ChildItem -Path (Join-Path (Split-Path (Split-Path $AndroidNdk -Parent) -Parent) "cmake") -Filter "cmake.exe" -Recurse -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1
    if ($sdkCmake) { $cmakeExe = $sdkCmake.FullName }
}
if (-not $cmakeExe) {
    $vsCmake = Get-ChildItem -Path "C:\Program Files\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1
    if ($vsCmake) { $cmakeExe = $vsCmake.FullName }
}
if (-not $cmakeExe) {
    throw "cmake.exe not found in PATH, Android SDK, or Visual Studio. Install CMake or add it to PATH."
}

# Locate Ninja
if (-not $NinjaPath) {
    $ninjaCmd = Get-Command ninja -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($ninjaCmd) {
        $NinjaPath = $ninjaCmd.Source
    } else {
        $sdkRoot = Split-Path (Split-Path $AndroidNdk -Parent) -Parent
        $sdkNinja = Get-ChildItem -Path (Join-Path $sdkRoot "cmake") -Filter "ninja.exe" -Recurse -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($sdkNinja) {
            $NinjaPath = $sdkNinja.FullName
        } elseif ($Env:LOCALAPPDATA) {
            $defaultSdkNinja = Get-ChildItem -Path (Join-Path $Env:LOCALAPPDATA "Android\Sdk\cmake") -Filter "ninja.exe" -Recurse -ErrorAction SilentlyContinue |
                Sort-Object FullName -Descending | Select-Object -First 1
            if ($defaultSdkNinja) { $NinjaPath = $defaultSdkNinja.FullName }
        }
        if (-not $NinjaPath) {
            $vsNinja = Get-ChildItem -Path "C:\Program Files\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" -ErrorAction SilentlyContinue |
                Sort-Object FullName -Descending | Select-Object -First 1
            if ($vsNinja) { $NinjaPath = $vsNinja.FullName }
        }
    }
}
if (-not $NinjaPath -or -not (Test-Path $NinjaPath)) {
    throw "ninja.exe not found. Install Ninja (or Android SDK CMake package) or pass -NinjaPath <path\to\ninja.exe>."
}
$NinjaPath = (Resolve-Path $NinjaPath).Path

$buildDir = Join-Path $oldPath "build_android_$Abi"
if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$limitedApiFlag = if ($UseLimitedApi) { "ON" } else { "OFF" }
$avifEncodeFlag = if ($EnableAvifEncode) { "ON" } else { "OFF" }
$ipoFlag = if ($EnableIpo) { "ON" } else { "OFF" }

Write-Host "=== sr-vulkan Android Build ==="
Write-Host "  NDK              : $AndroidNdk"
Write-Host "  ABI / API / STL  : $Abi / android-$ApiLevel / $Stl"
Write-Host "  CMake            : $cmakeExe"
Write-Host "  Ninja            : $NinjaPath"
Write-Host "  Python Include   : $cmakePythonIncludes"
Write-Host "  Python Library   : $(if ($cmakePythonLibrary) { $cmakePythonLibrary } else { '<none>' })"
Write-Host "  Limited API      : $limitedApiFlag (cp38-abi3)"
Write-Host "  AVIF Encode      : $avifEncodeFlag"
Write-Host "  Build Dir        : $buildDir"

$cmakeArgs = @(
    "-G", "Ninja",
    "-DCMAKE_MAKE_PROGRAM=$($NinjaPath.Replace('\', '/'))",
    "-DCMAKE_TOOLCHAIN_FILE=$($toolchainFile.Replace('\', '/'))",
    "-DANDROID_ABI=$Abi",
    "-DANDROID_PLATFORM=android-$ApiLevel",
    "-DANDROID_STL=$Stl",
    "-DCMAKE_BUILD_TYPE=Release",
    "-DNCNN_VULKAN=ON",
    "-DNCNN_SIMPLEVK=ON",
    "-DNCNN_BUILD_TOOLS=OFF",
    "-DNCNN_BUILD_EXAMPLES=OFF",
    "-DSR_USE_LIMITED_API=$limitedApiFlag",
    "-DUSE_FIND_PYTHON=OFF",
    "-DPython3_INCLUDE_DIRS=$cmakePythonIncludes",
    "-DVulkan_INCLUDE_DIR=$oldPathSlash/VulkanSDK/Include",
    "-DSR_ENABLE_AVIF_ENCODE=$avifEncodeFlag",
    "-DSR_ENABLE_IPO=$ipoFlag"
)
if ($cmakePythonLibrary) {
    $cmakeArgs += "-DPYTHON_LIBRARY=$cmakePythonLibrary"
}

Set-Location $buildDir
try {
    & $cmakeExe @cmakeArgs "$oldPathSlash/src"
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }

    & $cmakeExe --build . -j $Jobs
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed with exit code $LASTEXITCODE"
    }

    $soFile = Join-Path $buildDir "sr_vulkan.so"
    if (-not (Test-Path $soFile)) {
        throw "Build finished but sr_vulkan.so was not found at $soFile"
    }

    $llvmStrip = Join-Path $AndroidNdk "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe"
    if (Test-Path $llvmStrip) {
        & $llvmStrip --strip-unneeded $soFile
    }
} finally {
    Set-Location $oldPath
}

# Stage clean Android package directory
$stageDir = Join-Path $oldPath $PACKAGENAME
if (Test-Path $stageDir) {
    Remove-Item -Recurse -Force $stageDir
}
New-Item -ItemType Directory -Force -Path (Join-Path $stageDir "sr_vulkan") | Out-Null
Copy-Item -Force -Path "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md" -Destination $stageDir
Copy-Item -Force -Path "sr_vulkan\*.py", "sr_vulkan\*.pyi", "sr_vulkan\py.typed" -Destination (Join-Path $stageDir "sr_vulkan")
Copy-Item -Force -Path (Join-Path $buildDir "sr_vulkan.so") -Destination (Join-Path $stageDir "sr_vulkan\sr_vulkan.so")

$soSizeMB = [Math]::Round((Get-Item (Join-Path $stageDir "sr_vulkan\sr_vulkan.so")).Length / 1MB, 2)
Write-Host ""
Write-Host "Build succeeded! Output: $PACKAGENAME\sr_vulkan\sr_vulkan.so ($soSizeMB MB)"

# Directly build a cp38-abi3 wheel into dist/ via setup2.py
if ($BuildWheel) {
    if (-not $PlatName) {
        $PlatName = "android_${ApiLevel}_$($Abi -replace '-', '_')"
    }
    if (-not $PythonBin) {
        $pyCmd = Get-Command python -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $pyCmd) { $pyCmd = Get-Command python3 -ErrorAction SilentlyContinue | Select-Object -First 1 }
        if ($pyCmd) { $PythonBin = $pyCmd.Source }
    }
    if (-not $PythonBin) {
        throw "Python executable not found to package wheel. Pass -PythonBin <path\to\python.exe> or -BuildWheel:`$false."
    }

    $savedDir = Join-Path ([System.IO.Path]::GetTempPath()) ("sr_vulkan_pkg_" + [System.Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force -Path $savedDir | Out-Null
    $pkgPyd = Join-Path $oldPath "sr_vulkan\sr_vulkan.pyd"
    $pkgSo  = Join-Path $oldPath "sr_vulkan\sr_vulkan.so"
    try {
        if (Test-Path $pkgPyd) { Move-Item -Force $pkgPyd (Join-Path $savedDir "sr_vulkan.pyd") }
        if (Test-Path $pkgSo)  { Move-Item -Force $pkgSo  (Join-Path $savedDir "sr_vulkan.so") }
        Copy-Item -Force (Join-Path $stageDir "sr_vulkan\sr_vulkan.so") $pkgSo
        Write-Host "Packaging cp38-abi3 Android wheel (plat-name=$PlatName)..."
        & $PythonBin -B setup2.py bdist_wheel --plat-name="$PlatName"
        if ($LASTEXITCODE -ne 0) {
            throw "setup2.py bdist_wheel failed with exit code $LASTEXITCODE"
        }
        Get-ChildItem (Join-Path $oldPath "dist\*$PlatName*.whl") | Select-Object Name, @{n='MB';e={[math]::Round($_.Length/1MB,2)}}
    } finally {
        Remove-Item -Force -ErrorAction SilentlyContinue $pkgSo
        if (Test-Path (Join-Path $savedDir "sr_vulkan.pyd")) { Move-Item -Force (Join-Path $savedDir "sr_vulkan.pyd") $pkgPyd }
        if (Test-Path (Join-Path $savedDir "sr_vulkan.so"))  { Move-Item -Force (Join-Path $savedDir "sr_vulkan.so")  $pkgSo }
        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $savedDir
    }
}
