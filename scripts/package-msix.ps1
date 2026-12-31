<#
.SYNOPSIS
    Packages a Release build of Framebird.exe as an MSIX for the Microsoft Store.
.DESCRIPTION
    Needs the Android SDK's platform-tools (see copy-adb.ps1).
    The package is unsigned: the Store signs it on publication. To install it
    locally for testing, sign it with a test certificate first.
.EXAMPLE
    ./scripts/package-msix.ps1 -Version 0.2.0
    ./scripts/package-msix.ps1 -Version 0.2.0 -IdentityName 12345BirdsCode.Framebird `
        -Publisher "CN=1A2B3C4D-..." -PublisherDisplayName BirdsCode
#>
param(
    [Parameter(Mandatory)] [string]$Version,
    # Identity values default to placeholders; Store builds pass the Partner Center values.
    [string]$IdentityName = 'BirdsCode.Framebird',
    [string]$Publisher = 'CN=BirdsCode',
    [string]$PublisherDisplayName = 'BirdsCode',
    [string]$BuildDir = 'build/windows-release',
    [string]$OutDir = 'build/msix'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "Version must look like 1.2.3 (got '$Version')."
}
# The Store reserves the fourth (revision) field, so it is always 0.
$packageVersion = "$Version.0"

function Find-MakeAppx {
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    $tool = Get-ChildItem $kits -Directory -Filter '10.*' |
        Sort-Object { [version]$_.Name } -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64\makeappx.exe' } |
        Where-Object { Test-Path $_ } |
        Select-Object -First 1
    if (-not $tool) { throw 'makeappx.exe not found. Install the Windows 10/11 SDK.' }
    return $tool
}

$exe = Join-Path $root "$BuildDir/desktop/windows/Framebird.exe"
if (-not (Test-Path $exe)) { throw "Build Framebird first: $exe is missing." }

$layout = Join-Path $root "$OutDir/layout"
Remove-Item $layout -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $layout 'Assets') | Out-Null

Copy-Item $exe $layout
# The virtual camera's media source (see desktop/windows/README.md).
Copy-Item (Join-Path (Split-Path $exe) 'FramebirdCamera.dll') $layout
# Connects Android phones over USB.
& (Join-Path $PSScriptRoot 'copy-adb.ps1') -Destination (Join-Path $layout 'adb')
Copy-Item (Join-Path $root 'desktop/windows/packaging/Assets/*.png') (Join-Path $layout 'Assets')

$manifest = Get-Content (Join-Path $root 'desktop/windows/packaging/AppxManifest.xml.in') -Raw
$manifest = $manifest.Replace('@IDENTITY_NAME@', $IdentityName).
    Replace('@PUBLISHER@', [Security.SecurityElement]::Escape($Publisher)).
    Replace('@PUBLISHER_DISPLAY_NAME@', [Security.SecurityElement]::Escape($PublisherDisplayName)).
    Replace('@VERSION@', $packageVersion)
Set-Content (Join-Path $layout 'AppxManifest.xml') $manifest -Encoding utf8

$package = Join-Path $root "$OutDir/Framebird-$Version-x64.msix"
& (Find-MakeAppx) pack /o /d $layout /p $package | Out-Host
if ($LASTEXITCODE) { throw 'makeappx failed.' }

Write-Host "Packaged $package"
# Expose the path to GitHub Actions steps that follow.
if ($env:GITHUB_OUTPUT) { "package=$package" | Out-File $env:GITHUB_OUTPUT -Append -Encoding utf8 }
