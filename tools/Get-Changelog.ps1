# Returns the section of one version in a product's CHANGELOG.md.
param(
    [Parameter(Mandatory)]
    [string]$Product,

    [Parameter(Mandatory)]
    [string]$Version
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$path = Join-Path (Split-Path -Parent $PSScriptRoot) "runtime\products\$Product\CHANGELOG.md"
$changelogs = if (Test-Path -LiteralPath $path) {
    (Get-Content -Raw -Encoding UTF8 -LiteralPath $path).Replace("`r`n", "`n")
} else {
    ""
}
$changelog = [regex]::Match($changelogs, "(?ms)^## $([regex]::Escape($Version))[ ]*\n(.*?)(?=^## |\z)").Groups[1].Value.Trim()
if (-not $changelog -or $changelog.Length -gt 4000) {
    throw "$path needs a section '## $Version' with 1 to 4000 characters."
}
return $changelog
