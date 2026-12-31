<#
.SYNOPSIS
    Builds the standalone Windows installer (Framebird-Setup-<version>-x64.exe).
.DESCRIPTION
    Needs Inno Setup 6: winget install --id JRSoftware.InnoSetup -e --scope user
    Also needs the Android SDK's platform-tools (see copy-adb.ps1).
    The installer is unsigned unless signed separately, so Windows SmartScreen warns about it.
.EXAMPLE
    ./scripts/build-installer.ps1 -Version 0.2.0
    ./scripts/build-installer.ps1 -Version 0.2.0 -BinDir C:\path\to\binaries
#>
param(
    [Parameter(Mandatory)] [string]$Version,
    # Folder holding Framebird.exe and FramebirdCamera.dll.
    [string]$BinDir = 'build/windows-release/desktop/windows',
    [string]$OutDir = 'build/installer'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Version must look like 1.2.3 (got '$Version')." }

$compiler = @(
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $compiler) { throw 'Inno Setup 6 not found. Install it with: winget install --id JRSoftware.InnoSetup -e --scope user' }

Push-Location $root
try {
    $bin = (Resolve-Path $BinDir).Path
    foreach ($file in 'Framebird.exe', 'FramebirdCamera.dll') {
        if (-not (Test-Path (Join-Path $bin $file))) { throw "$file is missing from $bin." }
    }
    & (Join-Path $PSScriptRoot 'copy-adb.ps1') -Destination (Join-Path $bin 'adb')
    New-Item -ItemType Directory -Force $OutDir | Out-Null
    $out = (Resolve-Path $OutDir).Path

    & $compiler /Q "/DFramebirdVersion=$Version" "/DBinDir=$bin" "/DOutDir=$out" 'desktop/windows/packaging/framebird.iss'
    if ($LASTEXITCODE) { throw 'Inno Setup failed.' }

    $installer = Join-Path $out "Framebird-Setup-$Version-x64.exe"
    Write-Host "Built $installer"
    Write-Host "SHA-256: $((Get-FileHash $installer -Algorithm SHA256).Hash)"
}
finally {
    Pop-Location
}
