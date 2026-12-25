param(
    [string]$BuildDir = "build/dev",
    [switch]$Clean
)

# Build helper for the local Windows environment (Windows PowerShell 5.1+).
# It only changes environment variables inside this process; no global
# settings are modified and all build/temp files stay inside this project.

$ErrorActionPreference = "Stop"

$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$buildAbs = [System.IO.Path]::GetFullPath((Join-Path $root $BuildDir))
$rootPrefix = $root.TrimEnd('\') + '\'
if (-not ($buildAbs + '\').StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
    Write-Error "BuildDir must stay inside the project directory: $root"
    exit 2
}

function Find-FirstFile([string[]]$candidates) {
    foreach ($c in $candidates) {
        if ($c -and (Test-Path -LiteralPath $c -PathType Leaf)) {
            return $c
        }
    }
    return $null
}

# --- CMake (prefer PATH, else Visual Studio 2022 bundled CMake) ---
$cmakeCandidates = @()
$cmd = Get-Command cmake -ErrorAction SilentlyContinue
if ($cmd) { $cmakeCandidates += $cmd.Source }
if ($env:ISP_EVAL_CMAKE) { $cmakeCandidates += $env:ISP_EVAL_CMAKE }
$vsRoots = @(
    "D:\Program Files\Microsoft Visual Studio\2022\Community",
    "C:\Program Files\Microsoft Visual Studio\2022\Community",
    "D:\Program Files\Microsoft Visual Studio\2022\BuildTools",
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools",
    "D:\Program Files\Microsoft Visual Studio\2022\Professional",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional",
    "D:\Program Files\Microsoft Visual Studio\2022\Enterprise",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise"
)
foreach ($vs in $vsRoots) {
    $cmakeCandidates += (Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe")
}
$cmakeCandidates += @(
    "C:\Program Files\CMake\bin\cmake.exe",
    "C:\Program Files (x86)\CMake\bin\cmake.exe"
)
$cmake = Find-FirstFile $cmakeCandidates
$ctest = $null
if ($cmake) {
    $ctest = Join-Path (Split-Path -Parent $cmake) "ctest.exe"
    if (-not (Test-Path -LiteralPath $ctest -PathType Leaf)) { $ctest = $null }
}

# --- Ninja (bundled next to VS CMake, or PATH) ---
$ninjaCandidates = @()
$ncmd = Get-Command ninja -ErrorAction SilentlyContinue
if ($ncmd) { $ninjaCandidates += $ncmd.Source }
foreach ($vs in $vsRoots) {
    $ninjaCandidates += (Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe")
}
$ninja = Find-FirstFile $ninjaCandidates

# --- C compiler (MinGW-w64 GCC; MSVC present locally lacks Windows SDK) ---
$gccCandidates = @()
if ($env:ISP_EVAL_CC) { $gccCandidates += $env:ISP_EVAL_CC }
$gcmd = Get-Command gcc -ErrorAction SilentlyContinue
if ($gcmd) { $gccCandidates += $gcmd.Source }
$gccCandidates += @(
    "D:\Program Files\CodeBlocks\MinGW\bin\gcc.exe",
    "C:\Program Files\CodeBlocks\MinGW\bin\gcc.exe",
    "C:\msys64\ucrt64\bin\gcc.exe",
    "C:\msys64\mingw64\bin\gcc.exe",
    "C:\mingw64\bin\gcc.exe",
    "D:\Dev-Cpp\MinGW32\bin\gcc.exe"
)
$gcc = Find-FirstFile $gccCandidates
$mingwMake = $null
$gccDir = $null
if ($gcc) {
    $gccDir = Split-Path -Parent $gcc
    $mm = Join-Path $gccDir "mingw32-make.exe"
    if (Test-Path -LiteralPath $mm -PathType Leaf) { $mingwMake = $mm }
}

if (-not $cmake -or -not $ctest) {
    Write-Error "CMake/CTest not found. Install CMake 3.16+ or set ISP_EVAL_CMAKE to cmake.exe (not installed automatically)."
    exit 2
}
if (-not $gcc) {
    Write-Error "C compiler not found. Install MinGW-w64 GCC or set ISP_EVAL_CC to gcc.exe (not installed automatically)."
    exit 2
}
if (-not $ninja -and -not $mingwMake) {
    Write-Error "Neither Ninja nor mingw32-make found next to the toolchain."
    exit 2
}

# Build-local temp directory keeps all intermediate writes inside the project.
New-Item -ItemType Directory -Force -Path $buildAbs | Out-Null
$tmpDir = Join-Path $buildAbs "tmp"
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$env:TMP = $tmpDir
$env:TEMP = $tmpDir

if ($Clean -and (Test-Path -LiteralPath $buildAbs)) {
    Get-ChildItem -LiteralPath $buildAbs -Force | Remove-Item -Recurse -Force
    New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
}

$pathParts = @()
if ($ninja) { $pathParts += (Split-Path -Parent $ninja) }
if ($gccDir) { $pathParts += $gccDir }
$pathParts += $env:PATH
$env:PATH = ($pathParts -join ";")

Write-Host "project : $root"
Write-Host "build   : $buildAbs"
Write-Host "cmake   : $cmake"
Write-Host "ctest   : $ctest"
Write-Host "compiler: $gcc"
if ($ninja) { Write-Host "ninja   : $ninja" } else { Write-Host "make    : $mingwMake" }

$rootFwd = $root.Replace('\', '/')
$buildFwd = $buildAbs.Replace('\', '/')
$gccFwd = $gcc.Replace('\', '/')
$configureArgs = @(
    "-S", $rootFwd,
    "-B", $buildFwd,
    "-DCMAKE_C_COMPILER=$gccFwd",
    "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
)
if ($ninja) {
    $ninjaFwd = $ninja.Replace('\', '/')
    $configureArgs += @("-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=$ninjaFwd")
} else {
    $configureArgs += @("-G", "MinGW Makefiles")
}

& $cmake @configureArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $cmake --build $buildAbs --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $ctest --test-dir $buildAbs --output-on-failure
exit $LASTEXITCODE
