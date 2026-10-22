<#
.SYNOPSIS
    Configures, builds and tests Framebird inside the Visual Studio developer environment.
.EXAMPLE
    ./scripts/build.ps1
    ./scripts/build.ps1 -Release -SkipTests
    ./scripts/build.ps1 -Release -Version 0.2.0
#>
param(
    [switch]$Release,
    [switch]$SkipTests,
    # Overrides the version baked into the binaries (major.minor.patch).
    [string]$Version
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$preset = if ($Release) { 'windows-release' } else { 'windows-debug' }

function Enter-VsDevShell {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) { return }

    $installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
    $env:PATH = "$installer;$env:PATH" # the dev shell calls vswhere by name
    $vswhere = Join-Path $installer 'vswhere.exe'
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'Visual Studio with the "Desktop development with C++" workload was not found.' }

    Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Microsoft.VisualStudio.DevShell\Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

Enter-VsDevShell
Push-Location $root
try {
    $configureArgs = @('--preset', $preset)
    if ($Version) { $configureArgs += "-DFRAMEBIRD_VERSION=$Version" }
    cmake @configureArgs
    if ($LASTEXITCODE) { throw 'CMake configure failed.' }

    cmake --build --preset $preset
    if ($LASTEXITCODE) { throw 'Build failed.' }

    if (-not $SkipTests) {
        ctest --preset $preset
        if ($LASTEXITCODE) { throw 'Tests failed.' }
    }
}
finally {
    Pop-Location
}
