# Returns the path of the Tempest CLI: the requested one, else the first one installed.
param([string]$RequestedPath)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($RequestedPath)) {
    if (Test-Path -LiteralPath $RequestedPath -PathType Leaf) {
        return [System.IO.Path]::GetFullPath($RequestedPath)
    }

    $requestedCommand = Get-Command $RequestedPath -CommandType Application -ErrorAction SilentlyContinue
    if ($requestedCommand) {
        return $requestedCommand.Source
    }

    throw "Tempest CLI was not found at '$RequestedPath'."
}

$installedCommand = Get-Command "tempest-cli" -CommandType Application -ErrorAction SilentlyContinue
if ($installedCommand) {
    return $installedCommand.Source
}

$projectParent = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$localCandidates = @(
    # The launcher updates itself, so its CLI knows the current mod format.
    (Join-Path $env:LOCALAPPDATA "Programs\tempest-launcher-electron\resources\binaries\tempest.exe"),
    (Join-Path $projectParent "Tempest\Tempest.CLI\bin\Release\net10.0\Tempest.CLI.exe"),
    (Join-Path $projectParent "Tempest\Tempest.CLI\bin\Debug\net10.0\Tempest.CLI.exe")
)
$localCli = $localCandidates |
    Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
    Select-Object -First 1
if ($localCli) {
    return $localCli
}

throw "Tempest CLI was not found. Install 'tempest-cli' or the Tempest launcher, build the adjacent Tempest repository, or pass -TempestCliPath."
