<#
.SYNOPSIS
    Signs an Android app bundle for Google Play. Run it in a terminal: it asks for the password.
.DESCRIPTION
    Creates your upload key the first time. Keep the key file and its password somewhere safe,
    and out of this repository: every later update must be signed with the same key.
.EXAMPLE
    ./scripts/sign-android.ps1 -Bundle out/android/Framebird-0.3.0-unsigned.aab
#>
param(
    [Parameter(Mandatory)] [string]$Bundle,
    [string]$KeyStore = (Join-Path $HOME 'framebird-upload.jks'),
    [string]$Jdk = $env:JAVA_HOME
)

$ErrorActionPreference = 'Stop'
$alias = 'upload'

if (-not $Jdk -or -not (Test-Path (Join-Path $Jdk 'bin/jarsigner.exe'))) {
    throw 'No JDK found. Pass its folder with -Jdk, or set JAVA_HOME.'
}
$keytool = Join-Path $Jdk 'bin/keytool.exe'
$jarsigner = Join-Path $Jdk 'bin/jarsigner.exe'
$source = (Resolve-Path $Bundle).Path
$signed = $source -replace '(-unsigned)?\.aab$', '-signed.aab'

if (-not (Test-Path $KeyStore)) {
    Write-Host "Creating your upload key: $KeyStore"
    Write-Host 'Choose a password of at least 6 characters. Nothing appears while you type.'
    & $keytool -genkeypair -alias $alias -keyalg RSA -keysize 4096 -validity 10000 -storetype PKCS12 `
        -dname 'CN=Framebird' -keystore $KeyStore
    if ($LASTEXITCODE) { throw 'The key was not created.' }
}

& $jarsigner -keystore $KeyStore -sigalg SHA256withRSA -digestalg SHA-256 -signedjar $signed $source $alias
if ($LASTEXITCODE) { throw 'Signing failed.' }
& $jarsigner -verify $signed
if ($LASTEXITCODE) { throw 'The signature does not verify.' }

Write-Host "Ready to upload: $signed"
Write-Host "Back up $KeyStore and its password."
