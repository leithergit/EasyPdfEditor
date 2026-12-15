# Package EasyPdf Editor for Windows x64 (run in a "x64 Native Tools" prompt after building).
#   powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1 [-Build build]
# Result: dist\EasyPdfEditor-<ver>-win-x64\ (run EasyPdfEditor.exe) and a .zip of it.
# Not yet tested on Windows: see docs/BUILD.md.
param([string]$Build = "build")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$ver = (Select-String -Path CMakeLists.txt -Pattern 'project\(EasyPdfEditor VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$name = "EasyPdfEditor-$ver-win-x64"
$out = Join-Path $root "dist\$name"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
cmake --install $Build --prefix $out --config Release
$bin = Join-Path $out "bin"
# Qt runtime: only what a Widgets app needs (no QML, no software OpenGL, no D3D compiler).
windeployqt --release --no-opengl-sw --no-system-d3d-compiler --no-quick-import --no-network `
            --translations zh_CN,en (Join-Path $bin "EasyPdfEditor.exe")
# DLLs of vcpkg dependencies (none when built with the x64-windows-static-md triplet).
Get-ChildItem (Join-Path $Build "*.dll") -ErrorAction SilentlyContinue | Where-Object { $_.Name -ne "pdfium.dll" } |
  ForEach-Object { Copy-Item $_.FullName $bin -Force }
Compress-Archive -Path $out -DestinationPath "$out.zip" -Force
$size = (Get-ChildItem -Recurse $out | Measure-Object -Sum Length).Sum / 1MB
Write-Host ("installed size: {0:N1} MB; zip: {1:N1} MB" -f $size, ((Get-Item "$out.zip").Length / 1MB))
