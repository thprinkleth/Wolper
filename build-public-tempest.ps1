$ErrorActionPreference = "Stop"

& (Join-Path $PSScriptRoot "package-tempest.ps1") -Product public `
    -OutputDirectory (Join-Path $PSScriptRoot "output\release") @args
