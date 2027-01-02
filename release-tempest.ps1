# Releases new versions of public products:
#   .\release-tempest.ps1 <product>[, <product>...]
# The tag it pushes makes GitHub build, sign and publish a product. One with a
# private part, which GitHub doesn't have, is built and published here instead.
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string[]]$Product,

    # Checks everything and builds what is published here, but publishes and tags nothing.
    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Invoke-Git([string]$Repository, [string[]]$Arguments) {
    $output = git -C $Repository @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "git $($Arguments[0]) failed in $Repository."
    }
    return $output
}

function Assert-Pushed([string]$Repository) {
    if (Invoke-Git $Repository @("status", "--porcelain", "--ignore-submodules=all")) {
        throw "$Repository has uncommitted changes."
    }
    Invoke-Git $Repository @("fetch", "--quiet", "--tags", "origin")
    if (-not (Invoke-Git $Repository @("branch", "--remotes", "--contains", "HEAD"))) {
        throw "$Repository has commits that are not pushed."
    }
}

function Get-ApiVersion([string]$Revision) {
    $header = Invoke-Git $PSScriptRoot @("show", "${Revision}:runtime/src/Runtime/ProductExtension.h")
    return [regex]::Match($header -join "`n", 'ApiVersion = (\d+)').Groups[1].Value
}

Assert-Pushed $PSScriptRoot

# The submodules are the public products.
$publicProducts = Invoke-Git $PSScriptRoot @("config", "--file", ".gitmodules", "--get-regexp", "\.path$") |
    ForEach-Object { Split-Path -Leaf ($_ -split " ")[1] }

$releases = @(foreach ($name in $Product.ToLowerInvariant()) {
    if ($name -notin $publicProducts) {
        throw "'$name' is not a public product. Available: $($publicProducts -join ', ')"
    }

    $folder = Join-Path $PSScriptRoot "runtime\products\$name"
    Assert-Pushed $folder
    if (Invoke-Git $PSScriptRoot @("status", "--porcelain", "--", "runtime/products/$name")) {
        throw "Commit the update of runtime/products/$name here first."
    }

    $manifest = Get-Content -Raw -LiteralPath (Join-Path $folder "CMakeLists.txt")
    $hasPrivatePart = $manifest -cmatch 'PRIVATE_PART (\w+)'
    if ($hasPrivatePart) {
        $partFolder = Join-Path $folder $Matches[1]
        if (-not (Test-Path -LiteralPath (Join-Path $partFolder ".git"))) {
            throw "$partFolder is missing, so the release would lack that part."
        }
        Assert-Pushed $partFolder
    }

    if ($manifest -cnotmatch 'VERSION (\d+\.\d+\.\d+)(?=[\s)])') {
        throw "$name needs a release version, such as 5.4.2, in its CMakeLists.txt."
    }
    $version = $Matches[1]
    $tag = "$name-v$version"
    if (Invoke-Git $PSScriptRoot @("tag", "--list", $tag)) {
        throw "$tag is already released."
    }

    [pscustomobject]@{
        Name = $name
        Version = $version
        Tag = $tag
        Changelog = & (Join-Path $PSScriptRoot "tools\Get-Changelog.ps1") $name $version
        HasPrivatePart = $hasPrivatePart
        Package = $null
    }
})

# Mods built with different API versions ignore each other.
$apiVersion = Get-ApiVersion "HEAD"
$outdated = @(foreach ($name in $publicProducts) {
    $isReleased = Test-Path -LiteralPath (Join-Path $PSScriptRoot "runtime\products\$name\CHANGELOG.md")
    if ($name -in $releases.Name -or -not $isReleased) {
        continue
    }
    $lastTag = Invoke-Git $PSScriptRoot @("tag", "--list", "$name-v*", "--sort=-version:refname") | Select-Object -First 1
    if (-not $lastTag -or (Get-ApiVersion $lastTag) -ne $apiVersion) {
        $name
    }
})
if ($outdated) {
    throw "The product API is new since the last release of: $($outdated -join ', '). Release them together with $($releases.Name -join ', ')."
}

$outputDirectory = Join-Path $PSScriptRoot "output\release"
foreach ($release in $releases | Where-Object HasPrivatePart) {
    & (Join-Path $PSScriptRoot "package-tempest.ps1") $release.Name -OutputDirectory $outputDirectory
    $package = Get-Content -LiteralPath (Join-Path $PSScriptRoot "out\build\$($release.Name)\bin\wolper-packages.txt") -TotalCount 1
    $release.Package = Join-Path $outputDirectory ($package -split '\|')[5]
}

if ($DryRun) {
    Write-Host "Ready to release: $($releases.Tag -join ', ')" -ForegroundColor Green
    return
}

foreach ($release in $releases) {
    if ($release.HasPrivatePart) {
        & (Join-Path $PSScriptRoot "tools\Publish-Package.ps1") $release.Name $release.Version $release.Package
    }

    # Windows PowerShell passes quotes inside an argument unescaped.
    $message = $release.Changelog
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $message = $message.Replace('"', '\"')
    }
    # One push per tag: GitHub starts no workflow when more than three arrive at once.
    Invoke-Git $PSScriptRoot @("tag", "--annotate", $release.Tag, "--message", $message)
    Invoke-Git $PSScriptRoot @("push", "--quiet", "origin", "refs/tags/$($release.Tag)")
    if ($release.HasPrivatePart) {
        $repository = Invoke-Git $PSScriptRoot @("remote", "get-url", "origin")
        gh release create $release.Tag $release.Package --repo $repository --verify-tag --title $release.Tag --notes $message
        if ($LASTEXITCODE -ne 0) {
            throw "$($release.Tag) is published, but has no GitHub release."
        }
    } else {
        Write-Host "$($release.Tag) is pushed. GitHub builds and publishes it now." -ForegroundColor Green
    }
}
