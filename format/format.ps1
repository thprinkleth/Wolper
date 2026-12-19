param(
    [ValidateSet("all", "runtime", "products", "root")]
    [string]$Scope = "runtime",
    [switch]$Check,
    [string]$ClangFormat
)

$ErrorActionPreference = "Stop"

# This script lives in <repo>\format, so the repository root is one level up.
$scriptRoot = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Definition }
$repoRoot = Split-Path -Parent $scriptRoot

# The style file sits next to this script rather than at the repository root,
# so it has to be passed explicitly (plain "file" only searches parent folders).
$styleFile = Join-Path $scriptRoot ".clang-format"
$styleArgument = if (Test-Path -LiteralPath $styleFile) { "--style=file:$styleFile" } else { "--style=file" }

# Directory names that are never formatted, matched per path segment.
# ext and SDK hold third-party/generated code and stay untouched.
$excludedDirectories = @(
    "ext",
    "SDK",
    "sdk",
    "out",
    "build",
    "CMakeFiles",
    "cmake",
    "assets",
    "node_modules",
    ".git",
    ".github",
    ".idea",
    ".vs",
    ".vscode"
)

# Individual generated files that are never formatted.
$excludedFiles = @("SDK.hpp")

$sourceExtensions = @("*.c", "*.cc", "*.cpp", "*.cxx", "*.h", "*.hh", "*.hpp", "*.hxx", "*.inl", "*.ipp")

function Find-ClangFormat([string]$Explicit) {
    if ($Explicit) {
        if (-not (Test-Path -LiteralPath $Explicit)) {
            throw "clang-format not found at '$Explicit'."
        }
        return (Resolve-Path -LiteralPath $Explicit).Path
    }

    $command = Get-Command "clang-format" -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }

    $candidatePatterns = @(
        (Join-Path $env:LOCALAPPDATA "Programs\CLion*\bin\clang\win\*\clang-format.exe"),
        (Join-Path $env:LOCALAPPDATA "JetBrains\Toolbox\apps\*\*\*\bin\clang\win\*\clang-format.exe"),
        (Join-Path $env:ProgramFiles "JetBrains\*\bin\clang\win\*\clang-format.exe"),
        (Join-Path $env:ProgramFiles "LLVM\bin\clang-format.exe"),
        (Join-Path $env:ProgramFiles "Microsoft Visual Studio\*\*\VC\Tools\Llvm\*\bin\clang-format.exe"),
        (Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\*\*\VC\Tools\Llvm\*\bin\clang-format.exe")
    )
    foreach ($pattern in $candidatePatterns) {
        $match = Get-ChildItem -Path $pattern -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($match) { return $match.FullName }
    }

    # The pip "clang-format" wheel ships the binary next to the module.
    $python = Get-Command "python" -ErrorAction SilentlyContinue
    if ($python) {
        $probe = "import os,clang_format;print(os.path.join(os.path.dirname(clang_format.__file__),'data','bin','clang-format.exe'))"
        $fromPip = & $python.Source -c $probe 2>$null
        if ($LASTEXITCODE -eq 0 -and $fromPip -and (Test-Path -LiteralPath $fromPip)) {
            return $fromPip
        }
    }

    return $null
}

function Test-ExcludedPath([string]$FullPath) {
    $relative = $FullPath.Substring($repoRoot.Length).TrimStart([char]'\', [char]'/')
    $segments = @($relative -split "[\\/]")
    if ($segments.Length -gt 1) {
        foreach ($segment in $segments[0..($segments.Length - 2)]) {
            if ($segment -like "cmake-build-*") { return $true }
            if ($excludedDirectories -contains $segment) { return $true }
        }
    }
    return ($excludedFiles -contains $segments[-1])
}

$clangFormatPath = Find-ClangFormat $ClangFormat
if (-not $clangFormatPath) {
    Write-Host "clang-format was not found. Install it with one of:" -ForegroundColor Yellow
    Write-Host "    winget install --id LLVM.LLVM --source winget"
    Write-Host "    python -m pip install clang-format"
    Write-Host "    npm install --global clang-format"
    Write-Host "Or pass an explicit path: .\format.ps1 -ClangFormat 'C:\path\to\clang-format.exe'"
    exit 1
}

$versionLine = (& $clangFormatPath --version) -join " "
Write-Host "Using $clangFormatPath ($versionLine)" -ForegroundColor Cyan

switch ($Scope) {
    "runtime" { $searchRoots = @((Join-Path $repoRoot "runtime")) }
    "products" { $searchRoots = @((Join-Path $repoRoot "runtime\products")) }
    "root"    { $searchRoots = @((Join-Path $repoRoot "runtime")) }
    default   { $searchRoots = @($repoRoot) }
}

$files = @()
foreach ($root in $searchRoots) {
    if (-not (Test-Path -LiteralPath $root)) { continue }
    $files += Get-ChildItem -Path $root -Include $sourceExtensions -File -Recurse -ErrorAction SilentlyContinue |
        Where-Object { -not (Test-ExcludedPath $_.FullName) }
}
$files = $files | Sort-Object FullName -Unique

if (-not $files) {
    Write-Host "No source files matched scope '$Scope'." -ForegroundColor Yellow
    exit 0
}

Write-Host "$($files.Count) file(s) in scope '$Scope'."

if ($Check) {
    $failed = @()
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    foreach ($file in $files) {
        & $clangFormatPath $styleArgument --dry-run -Werror $file.FullName 2>&1 | Out-Null
        if ($LASTEXITCODE -ne 0) { $failed += $file.FullName }
    }
    $ErrorActionPreference = $previousPreference
    if ($failed) {
        Write-Host "$($failed.Count) file(s) are not formatted:" -ForegroundColor Red
        $failed | ForEach-Object { Write-Host "    $_" }
        exit 1
    }
    Write-Host "All files are already formatted." -ForegroundColor Green
    exit 0
}

# clang-format has an argument-length limit, so format in batches.
$batchSize = 60
for ($index = 0; $index -lt $files.Count; $index += $batchSize) {
    $batch = $files[$index..([Math]::Min($index + $batchSize - 1, $files.Count - 1))]
    & $clangFormatPath $styleArgument -i @($batch | ForEach-Object { $_.FullName })
    if ($LASTEXITCODE -ne 0) {
        throw "clang-format failed with exit code $LASTEXITCODE."
    }
}

Write-Host "Formatted $($files.Count) file(s)." -ForegroundColor Green

