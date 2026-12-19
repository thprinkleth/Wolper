$ErrorActionPreference = "Stop"

& (Join-Path $PSScriptRoot "package-tempest.ps1") -Product all -Internal `
    -OutputDirectory (Join-Path $PSScriptRoot "output\private") @args
