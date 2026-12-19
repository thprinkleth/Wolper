[CmdletBinding()]
param(
    [string]$Product = "all",

    [string]$OutputDirectory,

    [string]$TempestCliPath,

    [string]$SigningKeyPath,

    [switch]$SkipBuild,

    [switch]$Internal,

    [ValidatePattern('^\d+\.\d+\.\d+(?:[-+][0-9A-Za-z.-]+)?$')]
    [string]$Version
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$projectRoot = if (-not [string]::IsNullOrWhiteSpace($PSScriptRoot)) {
    $PSScriptRoot
} elseif (-not [string]::IsNullOrWhiteSpace($MyInvocation.MyCommand.Path)) {
    Split-Path -Parent $MyInvocation.MyCommand.Path
} else {
    (Get-Location).Path
}

if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $projectParent = Split-Path -Parent $projectRoot
    if ([string]::IsNullOrWhiteSpace($projectParent)) {
        $projectParent = $projectRoot
    }
    $OutputDirectory = Join-Path $projectParent "Tempest Mods"
}

$outputRoot = [System.IO.Path]::GetFullPath($OutputDirectory)

function Resolve-TempestCliPath {
    param(
        [string]$RequestedPath,
        [string]$ProjectRoot
    )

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

    $projectParent = Split-Path -Parent $ProjectRoot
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
}

$tempestCliExecutable = Resolve-TempestCliPath -RequestedPath $TempestCliPath -ProjectRoot $projectRoot

if ([string]::IsNullOrWhiteSpace($SigningKeyPath)) {
    if (-not [string]::IsNullOrWhiteSpace($env:WOLPER_SIGNING_KEY_PATH)) {
        $SigningKeyPath = $env:WOLPER_SIGNING_KEY_PATH
    } else {
        $SigningKeyPath = Join-Path $env:APPDATA "com.lowrezstudio.tempest\signing\tempest.key"
    }
}
$resolvedSigningKeyPath = [System.IO.Path]::GetFullPath($SigningKeyPath)
if (-not (Test-Path -LiteralPath $resolvedSigningKeyPath -PathType Leaf)) {
    throw "Wolper signing key was not found at '$resolvedSigningKeyPath'. Pass -SigningKeyPath or set WOLPER_SIGNING_KEY_PATH."
}

$Product = $Product.ToLowerInvariant()
if (-not $SkipBuild) {
    $buildScript = Join-Path $projectRoot "build.ps1"
    $buildProduct = if ($Product -in @("all", "allinone")) { "all" } else { $Product }
    $previousObfuscate = $env:WOLPER_OBFUSCATE
    try {
        $env:WOLPER_OBFUSCATE = "ON"
        & $buildScript $buildProduct -Internal:$Internal -StripSymbols
        if ($LASTEXITCODE -ne 0) {
            throw "The '$buildProduct' build failed with exit code $LASTEXITCODE."
        }
    } finally {
        $env:WOLPER_OBFUSCATE = $previousObfuscate
    }
}

# CMake lists every package its build produced, one per line, as
# name|product folder|metadata source|variant|version|archive|images folder|DLLs.
$buildNames = if ($Product -in @("all", "allinone")) {
    @("all")
} elseif ($SkipBuild -and $Product -ne "public") {
    @("all", $Product)
} else {
    @($Product)
}
$binDirectory = $buildNames |
    ForEach-Object { Join-Path $projectRoot ("out\build\" + $_ + "\bin") } |
    Where-Object { Test-Path -LiteralPath (Join-Path $_ "wolper-packages.txt") -PathType Leaf } |
    Select-Object -First 1
if (-not $binDirectory) {
    throw "No build output was found for '$Product'. Run this script without -SkipBuild first."
}

$packages = [ordered]@{}
foreach ($line in Get-Content -LiteralPath (Join-Path $binDirectory "wolper-packages.txt")) {
    if ([string]::IsNullOrWhiteSpace($line)) {
        continue
    }
    $name, $folder, $source, $variant, $productVersion, $archive, $images, $dlls = $line -split '\|', 8
    $packages[$name] = [pscustomobject]@{
        Folder = $folder
        Source = $source
        Variant = $variant
        Version = $productVersion
        Archive = $archive
        Images = $images
        Dlls = @($dlls -split ' ' | Where-Object { $_ })
    }
}

$selectedNames = if ($Product -in @("all", "public")) {
    @($packages.Keys)
} else {
    # A product folder selects all of its variants.
    @($packages.Keys | Where-Object { $_ -eq $Product -or $packages[$_].Folder -eq $Product })
}
if ($selectedNames.Count -eq 0) {
    throw "Unknown product '$Product'. Available: $($packages.Keys -join ', ')"
}

New-Item -ItemType Directory -Path $outputRoot -Force | Out-Null
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

foreach ($packageName in $selectedNames) {
    $package = $packages[$packageName]
    $metadataDirectory = Join-Path $projectRoot `
        ("runtime\products\" + $package.Folder + "\package\" + $package.Source)
    $readmePath = Join-Path $metadataDirectory "README.md"
    $manifestPath = Join-Path $metadataDirectory "manifest.toml"
    $iconPath = Join-Path $metadataDirectory "icon.png"

    foreach ($requiredFile in @($readmePath, $manifestPath, $iconPath)) {
        if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) {
            throw "Required package file is missing: $requiredFile"
        }
    }
    # The mod website shows only an icon the manifest names; it has no icon.png default.
    if ((Get-Content -Raw -LiteralPath $manifestPath) -notmatch '(?m)^icon\s*=\s*"icon\.png"\s*$') {
        throw "$manifestPath must set icon = ""icon.png""."
    }

    $dllPaths = [ordered]@{}
    foreach ($dllName in @($package.Dlls)) {
        $dllPath = Join-Path $binDirectory $dllName
        if (-not (Test-Path -LiteralPath $dllPath -PathType Leaf)) {
            throw "Built DLL '$dllName' was not found. Run this script without -SkipBuild first."
        }
        $dllPaths[$dllName] = $dllPath
    }

    $temporaryRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("wolper-tempest-" + [guid]::NewGuid().ToString("N"))
    $stagingDirectory = Join-Path $temporaryRoot "package"
    # Tempest injects dlls/64 into the Win64 client only.
    $stagingDllDirectory = Join-Path $stagingDirectory "dlls\64"
    $temporaryArchive = Join-Path $temporaryRoot $package.Archive

    try {
        New-Item -ItemType Directory -Path $stagingDllDirectory -Force | Out-Null
        Copy-Item -LiteralPath $readmePath -Destination (Join-Path $stagingDirectory "README.md")
        Copy-Item -LiteralPath $iconPath -Destination (Join-Path $stagingDirectory "icon.png")
        foreach ($dllName in $dllPaths.Keys) {
            Copy-Item -LiteralPath $dllPaths[$dllName] -Destination (Join-Path $stagingDllDirectory $dllName)
        }

        $stagedImageFiles = @()
        if ($package.Images) {
            if (-not (Test-Path -LiteralPath $package.Images -PathType Container)) {
                throw "Package images were not found in $($package.Images)."
            }
            $stagedImageDirectory = Join-Path $stagingDllDirectory "images"
            Copy-Item -LiteralPath $package.Images -Destination $stagedImageDirectory -Recurse
            $stagedImageFiles = @(
                Get-ChildItem -LiteralPath $stagedImageDirectory -File -Recurse
            )
            if ($stagedImageFiles.Count -eq 0) {
                throw "The package images folder $($package.Images) is empty."
            }
        }

        $stagedManifest = Join-Path $stagingDirectory "manifest.toml"
        # A product's version is its wolper_add_product() VERSION; -Version overrides every product's.
        $packageVersion = if ($Version) { $Version } else { $package.Version }
        if ($packageVersion -or $package.Variant) {
            $manifest = Get-Content -Raw -LiteralPath $manifestPath
            if ($packageVersion) {
                $versionLine = 'version = "' + $packageVersion + '"'
                if ($manifest -match '(?m)^version\s*=\s*"[^"]*"\s*$') {
                    $manifest = [regex]::Replace($manifest, '(?m)^version\s*=\s*"[^"]*"\s*$', $versionLine)
                } elseif ($manifest -match '(?m)^name\s*=\s*"[^"]*"[ \t]*\r?$') {
                    $manifest = [regex]::new('(?m)^(name\s*=\s*"[^"]*")[ \t]*(\r?)$').Replace(
                        $manifest, { param($m) $m.Groups[1].Value + $m.Groups[2].Value + "`n" + $versionLine + $m.Groups[2].Value }, 1)
                } else {
                    throw "No name field was found in $manifestPath to put the version after"
                }
            } elseif ($manifest -notmatch '(?m)^version\s*=\s*"[^"]*"\s*$') {
                throw "$manifestPath needs a version: its product declares none"
            }
            if ($package.Variant) {
                # A variant is its own mod: the first id and name are the mod's.
                $variantTitle = (Get-Culture).TextInfo.ToTitleCase($package.Variant)
                $manifest = [regex]::new('(?m)^id\s*=\s*"([^"]*)"').Replace(
                    $manifest, { param($m) 'id = "' + $m.Groups[1].Value + '-' + $package.Variant + '"' }, 1)
                $manifest = [regex]::new('(?m)^name\s*=\s*"([^"]*)"').Replace(
                    $manifest, { param($m) 'name = "' + $m.Groups[1].Value + ' ' + $variantTitle + '"' }, 1)
            }
            [System.IO.File]::WriteAllText(
                $stagedManifest,
                $manifest,
                (New-Object System.Text.UTF8Encoding($false))
            )
        } else {
            Copy-Item -LiteralPath $manifestPath -Destination $stagedManifest
        }

        & $tempestCliExecutable mod pack $stagingDirectory $temporaryArchive --key $resolvedSigningKeyPath
        if ($LASTEXITCODE -ne 0) {
            throw "Tempest CLI failed to package $($package.Archive) with exit code $LASTEXITCODE."
        }
        if (-not (Test-Path -LiteralPath $temporaryArchive -PathType Leaf)) {
            throw "Tempest CLI did not create the expected package: $temporaryArchive"
        }

        $expectedEntries = @(
            "CHECKSUMS",
            "CHECKSUMS.asc",
            "README.md",
            "SIGNER.pub",
            "icon.png",
            "manifest.toml"
        )
        foreach ($dllName in $dllPaths.Keys) {
            $expectedEntries += "dlls/64/$dllName"
        }
        foreach ($imageFile in $stagedImageFiles) {
            $relativeImage = $imageFile.FullName.Substring(
                $stagedImageDirectory.Length
            ).TrimStart([char[]]@('\', '/')).Replace('\', '/')
            $expectedEntries += "dlls/64/images/$relativeImage"
        }
        $expectedEntries = $expectedEntries | Sort-Object
        $zip = [System.IO.Compression.ZipFile]::OpenRead($temporaryArchive)
        try {
            $actualEntries = @(
                $zip.Entries |
                    Where-Object { $_.Name } |
                    ForEach-Object { $_.FullName.Replace('\', '/') }
            ) | Sort-Object
            $entryDifferences = @(Compare-Object $expectedEntries $actualEntries)
            if ($entryDifferences.Count -ne 0) {
                throw "Package verification failed for $($package.Archive): $($actualEntries -join ', ')"
            }

            $packedManifestReader = [System.IO.StreamReader]::new(
                $zip.GetEntry("manifest.toml").Open(),
                [System.Text.Encoding]::UTF8,
                $true
            )
            try {
                $packedManifest = $packedManifestReader.ReadToEnd()
            } finally {
                $packedManifestReader.Dispose()
            }
            # The mod repository refuses packages older than mod format 3; mod pack writes it.
            if ($packedManifest -notmatch '(?m)^\[build\]' -or $packedManifest -notmatch '(?m)^format\s*=\s*3\s*$') {
                throw "Package verification failed for $($package.Archive): it is not mod format 3. Update the Tempest CLI at '$tempestCliExecutable'."
            }

            $checksumsEntry = $zip.GetEntry("CHECKSUMS")
            if (-not $checksumsEntry) {
                throw "Package verification failed for $($package.Archive): CHECKSUMS is missing."
            }

            $signatureEntry = $zip.GetEntry("CHECKSUMS.asc")
            if (-not $signatureEntry) {
                throw "Package verification failed for $($package.Archive): CHECKSUMS.asc is missing."
            }

            $signatureReader = [System.IO.StreamReader]::new(
                $signatureEntry.Open(),
                [System.Text.Encoding]::UTF8,
                $true
            )
            try {
                $signatureContent = $signatureReader.ReadToEnd()
            } finally {
                $signatureReader.Dispose()
            }
            if (
                -not $signatureContent.Contains("-----BEGIN PGP SIGNATURE-----") -or
                -not $signatureContent.Contains("-----END PGP SIGNATURE-----")
            ) {
                throw "Package verification failed for $($package.Archive): CHECKSUMS.asc is not a valid armored PGP signature."
            }

            $checksumStream = $checksumsEntry.Open()
            $checksumReader = [System.IO.StreamReader]::new(
                $checksumStream,
                [System.Text.Encoding]::UTF8,
                $true
            )
            try {
                $checksumsContent = $checksumReader.ReadToEnd()
            } finally {
                $checksumReader.Dispose()
                $checksumStream.Dispose()
            }

            $checksumMap = @{}
            foreach ($checksumLine in ($checksumsContent -split "`r?`n")) {
                if ([string]::IsNullOrWhiteSpace($checksumLine)) {
                    continue
                }
                if ($checksumLine -notmatch '^([0-9A-Fa-f]{64})\s+(.+)$') {
                    throw "Package verification failed for $($package.Archive): invalid CHECKSUMS line '$checksumLine'."
                }

                $checksumPath = $Matches[2].Trim().TrimStart('*').Replace('\', '/')
                if ($checksumMap.ContainsKey($checksumPath)) {
                    throw "Package verification failed for $($package.Archive): duplicate checksum for '$checksumPath'."
                }
                $checksumMap[$checksumPath] = $Matches[1].ToLowerInvariant()
            }

            $payloadEntries = @(
                $zip.Entries |
                    Where-Object {
                        $_.Name -and
                        $_.FullName.Replace('\', '/') -notin @("CHECKSUMS", "CHECKSUMS.asc")
                    }
            )
            $payloadEntryNames = @(
                $payloadEntries |
                    ForEach-Object { $_.FullName.Replace('\', '/') }
            ) | Sort-Object
            $checksummedEntryNames = @($checksumMap.Keys) | Sort-Object
            $checksumEntryDifferences = @(Compare-Object $payloadEntryNames $checksummedEntryNames)
            if ($checksumEntryDifferences.Count -ne 0) {
                throw "Package verification failed for $($package.Archive): CHECKSUMS does not cover every payload entry."
            }

            foreach ($payloadEntry in $payloadEntries) {
                $payloadPath = $payloadEntry.FullName.Replace('\', '/')
                $payloadStream = $payloadEntry.Open()
                $sha256 = [System.Security.Cryptography.SHA256]::Create()
                try {
                    $actualHash = ([System.BitConverter]::ToString(
                        $sha256.ComputeHash($payloadStream)
                    )).Replace('-', '').ToLowerInvariant()
                } finally {
                    $sha256.Dispose()
                    $payloadStream.Dispose()
                }

                if ($actualHash -ne $checksumMap[$payloadPath]) {
                    throw "Package verification failed for $($package.Archive): checksum mismatch for '$payloadPath'."
                }
            }
        } finally {
            $zip.Dispose()
        }

        $finalArchive = Join-Path $outputRoot $package.Archive
        Copy-Item -LiteralPath $temporaryArchive -Destination $finalArchive -Force

        $sizeMiB = [math]::Round((Get-Item -LiteralPath $finalArchive).Length / 1MB, 2)
        Write-Host "Created $finalArchive ($sizeMiB MiB)" -ForegroundColor Green
    } finally {
        if (Test-Path -LiteralPath $temporaryRoot) {
            Remove-Item -LiteralPath $temporaryRoot -Recurse -Force
        }
    }
}
