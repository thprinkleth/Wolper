param(
    # The emsdk folder; EMSDK when it is set.
    [string]$Emsdk = $env:EMSDK
)

# Builds the browser viewers (the web preset) and stages each one bin\wolper-web.txt lists into
# output\web\<viewer>, with brotli copies of its page, scripts and WebAssembly beside them for a server to send as
# they are. Needs emsdk and a Rust nightly toolchain with rust-src.

$ErrorActionPreference = "Stop"

$environment = if ($Emsdk) { Join-Path $Emsdk "emsdk_env.ps1" }
if (-not $environment -or -not (Test-Path -LiteralPath $environment)) {
    throw "emsdk was not found. Set EMSDK or pass -Emsdk <emsdk folder>."
}
& $environment | Out-Null

Push-Location $PSScriptRoot
try {
    cmake --preset web
    if ($LASTEXITCODE -ne 0) { throw "Configuring the web preset failed." }
    cmake --build --preset web
    if ($LASTEXITCODE -ne 0) { throw "Building the web preset failed." }
}
finally {
    Pop-Location
}

$bin = Join-Path $PSScriptRoot "out\build\web\bin"
$output = Join-Path $PSScriptRoot "output\web"
$compressed = @(".html", ".js", ".wasm")
foreach ($viewer in Get-Content -LiteralPath (Join-Path $bin "wolper-web.txt")) {
    if (-not $viewer.Trim()) { continue }
    $from = Join-Path $bin "web\$viewer"
    $to = Join-Path $output $viewer
    if (Test-Path -LiteralPath $to) { Remove-Item -LiteralPath $to -Recurse -Force }
    Copy-Item -LiteralPath $from -Destination $to -Recurse

    foreach ($file in Get-ChildItem -LiteralPath $to -File | Where-Object { $_.Extension -in $compressed }) {
        $source = [System.IO.File]::OpenRead($file.FullName)
        $target = [System.IO.File]::Create($file.FullName + ".br")
        try {
            $brotli = [System.IO.Compression.BrotliStream]::new($target, [System.IO.Compression.CompressionLevel]::SmallestSize)
            $source.CopyTo($brotli)
            $brotli.Dispose()
        }
        finally {
            $source.Dispose()
            $target.Dispose()
        }
    }
    $size = (Get-ChildItem -LiteralPath $to -File -Filter *.br | Measure-Object Length -Sum).Sum
    Write-Host ("Staged {0} ({1:N1} MiB compressed)" -f $to, ($size / 1MB))
}
