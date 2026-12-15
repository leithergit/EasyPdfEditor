# Download a prebuilt PDFium (BSD-3/Apache-2.0) from github.com/bblanchon/pdfium-binaries
# into third_party\pdfium.  Usage:  powershell -ExecutionPolicy Bypass -File scripts\fetch-pdfium.ps1 [-Platform win-x64]
param([string]$Platform = "win-x64", [string]$Release = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "third_party\pdfium"
if ($Release) { $url = "https://github.com/bblanchon/pdfium-binaries/releases/download/$Release/pdfium-$Platform.tgz" }
else { $url = "https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-$Platform.tgz" }
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
New-Item -ItemType Directory -Force $dest | Out-Null
$tgz = Join-Path $env:TEMP "pdfium-$Platform.tgz"
Write-Host "Downloading $url"
Invoke-WebRequest -Uri $url -OutFile $tgz
tar -xzf $tgz -C $dest          # tar.exe ships with Windows 10 1803+
if (!(Test-Path (Join-Path $dest "include\fpdfview.h"))) { throw "PDFium headers missing" }
Write-Host "PDFium ready in $dest"
