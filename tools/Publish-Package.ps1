# Uploads a signed package to the mod website, where it goes live.
param(
    [Parameter(Mandatory)]
    [string]$Product,

    [Parameter(Mandatory)]
    [string]$Version,

    [Parameter(Mandatory)]
    [string]$Package,

    [string]$TempestCliPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# The game patches the mods work with.
$patches = @("8.1")

$changelog = & (Join-Path $PSScriptRoot "Get-Changelog.ps1") $Product $Version
# Windows PowerShell passes quotes inside an argument unescaped.
if ($PSVersionTable.PSVersion.Major -lt 7) {
    $changelog = $changelog.Replace('"', '\"')
}

$arguments = @("mod", "publish", $Package, "--changelog", $changelog)
$arguments += $patches | ForEach-Object { "--patch"; $_ }

# The website asks for a line about the mod with its first version.
$summaryPath = Join-Path (Split-Path -Parent $PSScriptRoot) "runtime\products\$Product\SUMMARY.txt"
if (Test-Path -LiteralPath $summaryPath) {
    $arguments += "--summary", (Get-Content -Encoding UTF8 -LiteralPath $summaryPath -TotalCount 1)
}

$tempestCli = & (Join-Path $PSScriptRoot "Resolve-TempestCli.ps1") $TempestCliPath
& $tempestCli @arguments
if ($LASTEXITCODE -ne 0) {
    throw "$Product $Version was not published."
}
