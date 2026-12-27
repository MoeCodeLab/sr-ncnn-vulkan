$ErrorActionPreference = "Stop"

$LIB_NAME='sr-vulkan'
$TAG_NAME='v3.3.0'
$PACKAGE_PREFIX=($LIB_NAME + '-' + $TAG_NAME)
$PACKAGENAME=($PACKAGE_PREFIX + '-windows')

$oldPath=$pwd
# Vulkan SDK
# $TRUE_FALSE=(Test-Path ".\VulkanSDK")

# if(! $TRUE_FALSE)
# {
#   Invoke-WebRequest -Uri `
#     https://sdk.lunarg.com/sdk/download/1.2.198.1/windows/VulkanSDK-1.2.198.1-Installer.exe?Human=true `
#     -OutFile VulkanSDK-1.2.198.1-Installer.exe
#   try
#   {
#     7z x -aoa .\VulkanSDK-1.2.198.1-Installer.exe -oVulkanSDK
#   }
#   Catch
#   {
#     &"C:\Program Files\7-Zip\7z.exe" x -aoa .\VulkanSDK-1.2.198.1-Installer.exe -oVulkanSDK
#   }
#   Remove-Item .\VulkanSDK\Demos, `
#               .\VulkanSDK\Samples, `
#               .\VulkanSDK\Third-Party, `
#               .\VulkanSDK\Tools, `
#               .\VulkanSDK\Tools32, `
#               .\VulkanSDK\Bin32, `
#               .\VulkanSDK\Lib32 `
#               -Recurse
# }

# Python (x86_64)
# $Env:pythonLocation='C:\Python37'
# $Env:VULKAN_SDK=((Get-Location).Path + '\VulkanSDK')

if(! $Env:PYTHON_BIN)
{
  $Env:PYTHON_BIN=(cmd /c where python|select -first 1)
}
$PYTHON_DIR=$Env:PYTHON_BIN.Replace("python.exe", "")
$V=(&$Env:PYTHON_BIN -c "import sys;print(f'{sys.version_info.major}{sys.version_info.minor}')" 2>&1)

$PYTHON_LIBRARIES="$($PYTHON_DIR + '\libs\python3.lib')"
$PYTHON_INCLUDE_DIRS="$($PYTHON_DIR + '\include')"

echo $PYTHON_DIR
echo $Env:PYTHON_BIN
echo $V
echo $PYTHON_INCLUDE_DIRS
echo $PYTHON_LIBRARIES
New-Item -ItemType Directory -Force -Path build_win | Out-Null
Set-Location .\build_win\
Remove-Item -Force -ErrorAction SilentlyContinue .\Release\sr_vulkan.pyd

cmake `
      -DVulkan_LIBRARY="..\VulkanSDK\windows\vulkan-1.lib" `
      -DVulkan_INCLUDE_DIR="..\VulkanSDK\Include" `
      -DCMAKE_BUILD_TYPE="Release" `
      -DNCNN_VULKAN=ON `
      -DNCNN_BUILD_TOOLS=OFF `
      -DNCNN_BUILD_EXAMPLES=OFF `
      -DSR_USE_LIMITED_API=ON `
      -DUSE_FIND_PYTHON=OFF `
      -DPython3_INCLUDE_DIRS="$PYTHON_INCLUDE_DIRS" `
      -DPYTHON_LIBRARY="$PYTHON_LIBRARIES" `
      -DCMAKE_VERBOSE_MAKEFILE=ON `
      ..\src
if ($LASTEXITCODE -ne 0) {
    Set-Location $oldPath
    throw "CMake configure failed with exit code $LASTEXITCODE"
}

cmake --build . --config Release -j
if ($LASTEXITCODE -ne 0) {
    Set-Location $oldPath
    throw "CMake build failed with exit code $LASTEXITCODE"
}

Set-Location .\Release\

$filePath = "sr_vulkan.pyd"
if (-not (Test-Path -Path $filePath)) {
    Set-Location $oldPath
    throw "Build succeeded but sr_vulkan.pyd was not found"
}

# Package into a fresh staging directory (excluding local test results and caches)
Set-Location $oldPath
if (Test-Path -Path $PACKAGENAME) {
    Remove-Item -Recurse -Force -Path $PACKAGENAME
}
New-Item -ItemType Directory -Force -Path "$($PACKAGENAME)\sr_vulkan" | Out-Null
Copy-Item -Force -Verbose -Path "README.md" -Destination "$($PACKAGENAME)"
Copy-Item -Force -Verbose -Path "LICENSE" -Destination "$($PACKAGENAME)"
Copy-Item -Force -Verbose -Path "sr_vulkan\*.py", "sr_vulkan\*.pyi", "sr_vulkan\py.typed" -Destination "$($PACKAGENAME)\sr_vulkan"
Copy-Item -Force -Verbose -Path "build_win\Release\sr_vulkan.pyd" -Destination "$($PACKAGENAME)\sr_vulkan"

$testRoot = (Resolve-Path "test").Path
$testDest = Join-Path $PACKAGENAME "test"
$excludedDirs = @('results', 'sr-tmp', '__pycache__')
Get-ChildItem -Path $testRoot -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($testRoot.Length).TrimStart('\', '/')
    $parts = $rel -split '[\\/]'
    if ($_.Extension -eq '.pyc') { return }
    if ($parts.Length -gt 1) {
        foreach ($seg in $parts[0..($parts.Length - 2)]) {
            if ($excludedDirs -contains $seg) { return }
        }
    }
    $targetFile = Join-Path $testDest $rel
    $targetDir = Split-Path -Parent $targetFile
    if (-not (Test-Path -Path $targetDir)) {
        New-Item -ItemType Directory -Force -Path $targetDir | Out-Null
    }
    Copy-Item -Force -Path $_.FullName -Destination $targetFile
}

# Directly build a cp38-abi3 wheel into dist/ via setup2.py (set BUILD_WHEEL=OFF to skip)
$buildWheel = if ($Env:BUILD_WHEEL) { $Env:BUILD_WHEEL } else { "ON" }
$platName = if ($Env:PLAT_NAME) { $Env:PLAT_NAME } else { "win_amd64" }
if ($buildWheel -ne "OFF") {
    $savedDir = Join-Path ([System.IO.Path]::GetTempPath()) ("sr_vulkan_pkg_" + [System.Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force -Path $savedDir | Out-Null
    $pkgPyd = Join-Path $oldPath "sr_vulkan\sr_vulkan.pyd"
    $pkgSo  = Join-Path $oldPath "sr_vulkan\sr_vulkan.so"
    try {
        if (Test-Path $pkgPyd) { Move-Item -Force $pkgPyd (Join-Path $savedDir "sr_vulkan.pyd") }
        if (Test-Path $pkgSo)  { Move-Item -Force $pkgSo  (Join-Path $savedDir "sr_vulkan.so") }
        Copy-Item -Force (Join-Path $oldPath "build_win\Release\sr_vulkan.pyd") $pkgPyd
        Write-Host "Packaging cp38-abi3 wheel (plat-name=$platName)..."
        & $Env:PYTHON_BIN -B setup2.py bdist_wheel --plat-name="$platName"
        if ($LASTEXITCODE -ne 0) {
            throw "setup2.py bdist_wheel failed with exit code $LASTEXITCODE"
        }
        Get-ChildItem (Join-Path $oldPath "dist\*$platName*.whl") | Select-Object Name, @{n='MB';e={[math]::Round($_.Length/1MB,2)}}
    } finally {
        Remove-Item -Force -ErrorAction SilentlyContinue $pkgPyd
        if (Test-Path (Join-Path $savedDir "sr_vulkan.pyd")) { Move-Item -Force (Join-Path $savedDir "sr_vulkan.pyd") $pkgPyd }
        if (Test-Path (Join-Path $savedDir "sr_vulkan.so"))  { Move-Item -Force (Join-Path $savedDir "sr_vulkan.so")  $pkgSo }
        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $savedDir
    }
}

