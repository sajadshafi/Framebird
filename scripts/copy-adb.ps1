<#
.SYNOPSIS
    Copies adb, which carries the connection to Android phones over USB, into a folder.
.DESCRIPTION
    Taken from the Android SDK's platform-tools, unchanged, with its licence notices.
    Used by the packaging scripts; Framebird looks for adb\adb.exe next to Framebird.exe.
.EXAMPLE
    ./scripts/copy-adb.ps1 -Destination build/windows-release/desktop/windows/adb
#>
param(
    [Parameter(Mandatory)] [string]$Destination,
    [string]$Sdk = $env:ANDROID_HOME
)

$ErrorActionPreference = 'Stop'

if (-not $Sdk) { $Sdk = "$env:LOCALAPPDATA\Android\Sdk" }
$tools = Join-Path $Sdk 'platform-tools'
if (-not (Test-Path (Join-Path $tools 'adb.exe'))) {
    throw "adb.exe not found in $tools. Install the Android SDK's platform-tools and point ANDROID_HOME at the SDK."
}

New-Item -ItemType Directory -Force $Destination | Out-Null
foreach ($file in 'adb.exe', 'AdbWinApi.dll', 'AdbWinUsbApi.dll', 'NOTICE.txt') {
    Copy-Item (Join-Path $tools $file) $Destination -Force
}
