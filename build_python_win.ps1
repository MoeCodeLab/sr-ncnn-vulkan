# Build a Windows CPython Stable ABI extension and an isolated wheel.
param(
    [ValidateSet("x64","arm64","all")]
    [string]$Arch = "x64",
    [string]$PythonBin = $(if ($env:PYTHON_BIN) { $env:PYTHON_BIN } else { "python" }),
    [string]$Arm64PythonRoot = $env:PYTHON_ARM64_ROOT,
    [string]$PlatName = $env:PLAT_NAME,
    [bool]$BuildWheel = ($env:BUILD_WHEEL -notin "OFF","0","false"),
    [int]$Jobs = $(if ($env:JOBS) { $env:JOBS } else { [Environment]::ProcessorCount })
)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\tools\capi_build.ps1"

function Get-SrArm64PythonRoot {
    # Only the import library and headers are used. Never execute target Python.
    if ($Arm64PythonRoot) { return (Resolve-Path -LiteralPath $Arm64PythonRoot).Path }
    $cache = Join-Path $PSScriptRoot "build_capi\pythonarm64-3.11.9"
    $package = Join-Path $cache "pythonarm64.3.11.9.nupkg"
    $sdk = Join-Path $cache "tools"
    $expected = "2F5B3BEE38850FDDE1B44227A23B8130D329839558376D2EB11099CE2B2CC33C"
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    if (-not (Test-Path -LiteralPath $package)) {
        $url = "https://api.nuget.org/v3-flatcontainer/pythonarm64/3.11.9/pythonarm64.3.11.9.nupkg"
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile "$package.part"
        if ((Get-FileHash -LiteralPath "$package.part").Hash -ne $expected) { throw "Python ARM64 download checksum mismatch" }
        Move-Item -LiteralPath "$package.part" -Destination $package
    }
    if ((Get-FileHash -LiteralPath $package).Hash -ne $expected) { throw "Invalid ARM64 SDK cache: $package" }
    if (-not (Test-Path -LiteralPath "$sdk\libs\python3.lib") -or -not (Test-Path -LiteralPath "$sdk\include\Python.h")) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead($package)
        try {
            foreach ($entry in $zip.Entries) {
                if ($entry.FullName -notmatch '^tools/(include/.+\.h|libs/python3\.lib)$') { continue }
                $dest = Join-Path $cache $entry.FullName
                New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
            }
        } finally { $zip.Dispose() }
    }
    return $sdk
}

foreach ($cpu in Get-SrWindowsArchitectures $Arch) {
    $tag = if ($cpu -eq "arm64") { "win_arm64" } else { "win_amd64" }
    if ($BuildWheel -and $PlatName -and ($Arch -eq "all" -or $PlatName -ne $tag)) {
        throw "PLAT_NAME must match -Arch. Leave it unset for automatic selection."
    }
    if ($cpu -eq "arm64") {
        $sdk = Get-SrArm64PythonRoot
        # Share the Full dependency cache with the ARM64 native build.
        $dir = Join-Path $PSScriptRoot "build_capi\arm64\full"
    } else {
        $sdk = & $PythonBin -B -c "import sys; print(sys.base_prefix)"
        if ($LASTEXITCODE -ne 0) { throw "Failed to locate the host Python installation" }
        $dir = Join-Path $PSScriptRoot "build_win"
    }
    foreach ($file in "include\Python.h","libs\python3.lib") {
        if (-not (Test-Path -LiteralPath (Join-Path $sdk $file))) { throw "Missing $cpu Python SDK file: $sdk\$file" }
    }
    if (Test-Path -LiteralPath "$sdk\python3.dll") { Assert-SrWindowsBinary "$sdk\python3.dll" $cpu }
    $options = @(Get-SrWindowsOptions $cpu)
    Invoke-SrCMake -S "$PSScriptRoot\src" -B $dir @options "-DSR_BUILD_PYTHON=ON" "-DSR_USE_LIMITED_API=ON" `
        "-DSR_CODEC_PROFILE=FULL" "-DUSE_FIND_PYTHON=OFF" "-DPython3_INCLUDE_DIRS=$sdk\include" "-DPYTHON_LIBRARY=$sdk\libs\python3.lib"
    Invoke-SrCMake --build $dir --config Release --target sr-vulkan -j $Jobs
    $binary = Join-Path $dir "Release\sr_vulkan.pyd"
    Assert-SrWindowsBinary $binary $cpu
    $pack = @("-B", "$PSScriptRoot\tools\package_windows.py", $binary, $cpu)
    if ($BuildWheel) { $pack += "--wheel" }
    & $PythonBin @pack
    if ($LASTEXITCODE -ne 0) { throw "Windows $cpu packaging failed ($LASTEXITCODE)" }
}
