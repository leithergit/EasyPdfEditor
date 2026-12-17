# Fetches the XFA engine for EasyPdf's "xfa" plugin: the official PDFium build with V8 and XFA
# from pdfium-binaries (Apache-2.0 packaging of PDFium BSD-3 + V8 BSD-3), into the plugin folder.
# It only copies pdfium.dll into that folder: nothing is installed, no registry, no system change.
#
#   powershell -ExecutionPolicy Bypass -File fetch-pdfium-xfa.ps1 [-PluginDir DIR] [-Arch x64|arm64|x86]
#
# PluginDir defaults to the folder of this script when easypdf-xfa-helper.exe is there (the script
# ships in <app>\plugins\xfa\). Version: -Version or $env:PDFIUM_XFA_VERSION (default: tested one).
# Source: NuGet package bblanchon.PDFiumV8.Win32 (checked against a known SHA-256 for the default
# version); if NuGet cannot be reached, the GitHub release pdfium-v8-win-<arch>.tgz (needs tar.exe,
# present on Windows 10 1803 and later).
param(
  [string]$PluginDir = "",
  [string]$Arch = "x64",  # the helper is an x64 program
  [string]$Version = $(if ($env:PDFIUM_XFA_VERSION) { $env:PDFIUM_XFA_VERSION } else { "161.0.8206" })
)
$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$ProgressPreference = "SilentlyContinue"  # Invoke-WebRequest is very slow with the progress bar

if (-not $PluginDir) {
  if (Test-Path (Join-Path $PSScriptRoot "easypdf-xfa-helper.exe")) { $PluginDir = $PSScriptRoot }
  else { Write-Error "usage: fetch-pdfium-xfa.ps1 -PluginDir <EasyPdf>\plugins\xfa" }
}
if (-not (Test-Path $PluginDir -PathType Container)) { Write-Error "no such folder: $PluginDir" }

$pkg = "bblanchon.pdfiumv8.win32"
$known = @{ "161.0.8206" = "a3e98623805f6a16614c52fad7b6fd97a329fb12e88a917be9176097fdc7123f" }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("easypdf-xfa-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmp | Out-Null
$out = Join-Path $tmp "pdfium.dll"
try {
  $url = "https://api.nuget.org/v3-flatcontainer/$pkg/$Version/$pkg.$Version.nupkg"
  $nupkg = Join-Path $tmp "p.zip"
  $fromNuget = $true
  try {
    Write-Host "fetching $url"
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $nupkg
  } catch { $fromNuget = $false }
  if ($fromNuget) {
    $got = (Get-FileHash -Algorithm SHA256 $nupkg).Hash.ToLower()
    if ($known.ContainsKey($Version)) {
      if ($got -ne $known[$Version]) { Write-Error "checksum mismatch ($got): refusing it" }
    } else { Write-Host "note: no known checksum for $Version; sha256 $got" }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($nupkg)
    try {
      # Only this one member is extracted, so the archive's other paths never land anywhere.
      $entry = $zip.GetEntry("runtimes/win-$Arch/native/pdfium.dll")
      if (-not $entry) { Write-Error "the package has no win-$Arch pdfium.dll" }
      [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $out, $true)
    } finally { $zip.Dispose() }
  } else {
    $build = $Version.Split(".")[-1]
    $gh = "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/$build/pdfium-v8-win-$Arch.tgz"
    Write-Host "NuGet unreachable; fetching $gh"
    $tgz = Join-Path $tmp "p.tgz"
    Invoke-WebRequest -UseBasicParsing -Uri $gh -OutFile $tgz
    & tar.exe -xzf $tgz -C $tmp "bin/pdfium.dll"
    if ($LASTEXITCODE -ne 0) { Write-Error "cannot unpack $tgz" }
    Move-Item -Force (Join-Path $tmp "bin\pdfium.dll") $out
  }
  Move-Item -Force $out (Join-Path $PluginDir "pdfium.dll")
  @"
pdfium.dll: PDFium with V8 and XFA, version $Version (win-$Arch), from pdfium-binaries
(https://github.com/bblanchon/pdfium-binaries). PDFium: BSD-3-Clause and Apache-2.0;
V8: BSD-3-Clause; packaging: Apache-2.0. Third-party notices: see that project's licenses.
"@ | Set-Content -Encoding UTF8 (Join-Path $PluginDir "PDFIUM-XFA.txt")
  $size = (Get-Item (Join-Path $PluginDir "pdfium.dll")).Length
  Write-Host "saved $(Join-Path $PluginDir 'pdfium.dll') ($size bytes)"
} finally {
  Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
