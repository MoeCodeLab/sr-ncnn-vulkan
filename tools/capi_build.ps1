# Shared by the Windows host builds for Windows and Android.
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    foreach ($edition in "Professional", "Enterprise", "Community", "BuildTools") {
        $dir = "C:\Program Files\Microsoft Visual Studio\2022\$edition\Common7\IDE\CommonExtensions\Microsoft\CMake"
        if (Test-Path "$dir\CMake\bin\cmake.exe") {
            $env:PATH = "$dir\CMake\bin;$dir\Ninja;$env:PATH"
            break
        }
    }
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
        $env:PATH = "C:\Program Files\CMake\bin;$env:PATH"
    }
}

function Get-SrCodecProfiles([string]$Selection) {
    switch ($Selection) {
        "BOTH"   { "standard", "full" }
        "MOBILE" { "standard" }
        default  { $Selection.ToLowerInvariant() }
    }
}

function Invoke-SrCMake {
    & cmake @args
    if ($LASTEXITCODE -ne 0) {
        throw "CMake failed with exit code $LASTEXITCODE (cmake $args)"
    }
}

function Get-SrWindowsArchitectures([string]$Arch) {
    if ($Arch -eq "all") { return "x64", "arm64" }
    return $Arch.ToLowerInvariant()
}

function Get-SrWindowsOptions([string]$Architecture) {
    # With VS generators CMAKE_SYSTEM_PROCESSOR can describe the host.
    # Forward the target to the external codec projects as well as to ncnn.
    if ($Architecture -eq 'arm64') {
        '-A', 'ARM64', '-DCMAKE_SYSTEM_NAME=Windows', '-DCMAKE_SYSTEM_PROCESSOR=ARM64', '-DSR_ENABLE_IPO=OFF'
    } elseif ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') {
        '-A', 'x64', '-DCMAKE_SYSTEM_NAME=Windows', '-DCMAKE_SYSTEM_PROCESSOR=AMD64'
    }
    '-DCMAKE_BUILD_TYPE=Release', '-DNCNN_VULKAN=ON', '-DNCNN_SIMPLEVK=ON',
    '-DNCNN_BUILD_TOOLS=OFF', '-DNCNN_BUILD_EXAMPLES=OFF',
    "-DVulkan_INCLUDE_DIR=$PSScriptRoot\..\VulkanSDK\Include"
}

function Assert-SrWindowsBinary([string]$Path, [string]$Architecture) {
    $expected = if ($Architecture -eq 'arm64') { 0xAA64 } else { 0x8664 }
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead((Resolve-Path -LiteralPath $Path).Path))
    try {
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $expected) {
            throw "Expected a Windows $Architecture binary: $Path"
        }
    } finally {
        $reader.Dispose()
    }
}
