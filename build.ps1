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

$PYTHON_LIBRARIES="$($PYTHON_DIR + '\libs\python3.lib;' + $PYTHON_DIR + "\libs\python" + $V + ".lib")"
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

