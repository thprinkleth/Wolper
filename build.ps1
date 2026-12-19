param(
    # "all", "public" (the products whose manifest passes PUBLIC), or the name
    # of a folder under runtime/products.
    [string]$Product = "all",

    # Enables the features public releases leave out; never with "public".
    [switch]$Internal,

    # Strips the debug directory and PDB from the DLLs. The packaging scripts
    # pass this so shipped mods carry the smallest symbol surface; a plain local
    # build keeps symbols for crash analysis.
    [switch]$StripSymbols
)

$ErrorActionPreference = "Stop"

$Product = $Product.ToLowerInvariant()
$productManifest = Join-Path $PSScriptRoot ("runtime\products\" + $Product + "\CMakeLists.txt")
if ($Product -notin @("all", "public") -and -not (Test-Path -LiteralPath $productManifest -PathType Leaf)) {
    throw "Unknown product '$Product'. Use 'all', 'public' or the name of a folder under runtime\products."
}
if ($Internal -and $Product -eq "public") {
    throw "The public selection is never an internal build."
}

function Find-FirstCommand([string]$Name, [string[]]$Candidates) {
    foreach ($candidate in $Candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            return $candidate
        }
    }
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    return $null
}

$programFilesX86 = [Environment]::GetFolderPath("ProgramFilesX86")
$vswhere = Join-Path $programFilesX86 "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $vsInstall = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    if ($vsInstall) {
        $devShell = Join-Path $vsInstall "Common7\Tools\Launch-VsDevShell.ps1"
        if (Test-Path -LiteralPath $devShell) {
            & $devShell -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
        }
    }
}

$clionRoot = Join-Path $env:LOCALAPPDATA "Programs\CLion 3"
$cmake = Find-FirstCommand "cmake" @(
    (Join-Path $clionRoot "bin\cmake\win\x64\bin\cmake.exe"),
    $(if ($vsInstall) {
        Join-Path $vsInstall "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    })
)
$ninja = Find-FirstCommand "ninja" @(
    (Join-Path $clionRoot "bin\ninja\win\x64\ninja.exe"),
    $(if ($vsInstall) {
        Join-Path $vsInstall "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
    })
)

if (-not $cmake) {
    throw "CMake was not found. Install CMake or use CLion/Visual Studio's bundled copy."
}
if (-not $ninja) {
    throw "Ninja was not found. Install Ninja or use CLion/Visual Studio's bundled copy."
}

$env:PATH = "$(Split-Path -Parent $ninja);$env:PATH"
$binaryDirectory = Join-Path $PSScriptRoot ("out\build\" + $Product)
# WOLPER_BUILD_AFFINITY (hex CPU mask, e.g. 0xFFFF0000) keeps the build off
# chosen cores; ninja and every compiler inherit this process's affinity.
$process = [System.Diagnostics.Process]::GetCurrentProcess()
$previousAffinity = $process.ProcessorAffinity
if ($env:WOLPER_BUILD_AFFINITY) {
    $process.ProcessorAffinity = [IntPtr][Convert]::ToInt64($env:WOLPER_BUILD_AFFINITY, 16)
}
Push-Location $PSScriptRoot
try {
    $internalBuild = if ($Internal) { "ON" } else { "OFF" }
    $shipSymbols = if ($StripSymbols) { "OFF" } else { "ON" }
    # Pass the obfuscation gate explicitly from the WOLPER_OBFUSCATE environment
    # variable (default OFF) so a cached value can never override it: a -D on the
    # configure wins over the cache, so toggling the env takes effect without
    # having to wipe the build directory first.
    $obfuscate = if ($env:WOLPER_OBFUSCATE) { $env:WOLPER_OBFUSCATE } else { "OFF" }
    # Forward the opt-in flatten list (basenames of obfuscated sources to also
    # build with -irobf-fla) the same way, so a release/IDE run can request it
    # without a manual CMake -D. Empty by default; only takes effect when
    # obfuscation is ON.
    $flatten = if ($env:WOLPER_OBF_FLATTEN) { $env:WOLPER_OBF_FLATTEN } else { "" }
    & $cmake --preset all -B $binaryDirectory "-DWOLPER_PRODUCT=$Product" "-DWOLPER_INTERNAL_BUILD=$internalBuild" "-DWOLPER_SHIP_SYMBOLS=$shipSymbols" "-DWOLPER_OBFUSCATE=$obfuscate" "-DWOLPER_OBF_FLATTEN=$flatten"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    & $cmake --build $binaryDirectory
    exit $LASTEXITCODE
} finally {
    $process.ProcessorAffinity = $previousAffinity
    Pop-Location
}
