<#
.SYNOPSIS
    Renders the Microsoft Store listing art from assets/store/art.html to PNG.
.DESCRIPTION
    Uses headless Chrome or Edge at device scale 1, so each PNG is exactly the
    size Partner Center asks for. Output: assets/store/*.png
.EXAMPLE
    ./scripts/render-store-art.ps1
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$browser = @(
    "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
    "${env:ProgramFiles(x86)}\Google\Chrome\Application\chrome.exe",
    "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
    "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $browser) { throw 'Chrome or Edge is required to render the store art.' }

$page = ([Uri](Join-Path $root 'assets/store/art.html')).AbsoluteUri
# Headless windows have a minimum width of a few hundred pixels, so small art is
# rendered large (Render) and scaled down to its final size (Width x Height).
$art = @(
    @{ Kind = 'poster'; Width = 1440; Height = 2160; Render = 1;   File = 'poster-art-9x16.png' },
    @{ Kind = 'box';    Width = 2160; Height = 2160; Render = 1;   File = 'box-art-1x1.png' },
    @{ Kind = 'tile';   Width = 300;  Height = 300;  Render = 4;   File = 'app-tile-icon-300.png' },
    @{ Kind = 'tile';   Width = 150;  Height = 150;  Render = 8;   File = 'app-tile-icon-150.png' },
    @{ Kind = 'tile';   Width = 71;   Height = 71;   Render = 16;  File = 'app-tile-icon-71.png' }
)

Add-Type -AssemblyName System.Drawing

function Resize-Png([string]$Source, [string]$Target, [int]$Width, [int]$Height) {
    $image = [System.Drawing.Image]::FromFile($Source)
    $bitmap = New-Object System.Drawing.Bitmap $Width, $Height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $graphics.DrawImage($image, 0, 0, $Width, $Height)
    $bitmap.Save($Target, [System.Drawing.Imaging.ImageFormat]::Png)
    $graphics.Dispose(); $bitmap.Dispose(); $image.Dispose()
}

foreach ($item in $art) {
    $out = Join-Path $root "assets/store/$($item.File)"
    $shot = if ($item.Render -gt 1) { Join-Path $env:TEMP "framebird-$($item.Kind).png" } else { $out }
    $width = $item.Width * $item.Render
    $height = $item.Height * $item.Render
    Remove-Item $shot -ErrorAction SilentlyContinue
    & $browser --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=1 `
        "--window-size=$width,$height" "--screenshot=$shot" "$page`?kind=$($item.Kind)" 2>$null | Out-Null
    if (-not (Test-Path $shot)) { throw "Rendering $($item.File) failed." }
    if ($shot -ne $out) {
        Resize-Png $shot $out $item.Width $item.Height
        Remove-Item $shot
    }
    Write-Host "wrote $out"
}
