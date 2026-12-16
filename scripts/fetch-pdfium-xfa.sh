#!/usr/bin/env bash
# Fetches the XFA engine for EasyPdf's "xfa" plugin: the official PDFium build with V8 and XFA
# from pdfium-binaries (Apache-2.0 packaging of PDFium BSD-3 + V8 BSD-3), into the plugin folder.
# It only copies one library file into that folder: nothing is installed, no system change.
#
#   fetch-pdfium-xfa.sh [PLUGIN_DIR] [--os linux|mac|win] [--arch x64|arm64|x86]
#
# PLUGIN_DIR defaults to the folder of this script when easypdf-xfa-helper is there (the script
# ships in <app>/plugins/xfa/). Version: $PDFIUM_XFA_VERSION (default below, the tested one).
# Source: NuGet package bblanchon.PDFiumV8.* (checked against a known SHA-256 for the default
# version); if NuGet cannot be reached, the GitHub release pdfium-v8-<os>-<arch>.tgz.
set -euo pipefail

VERSION="${PDFIUM_XFA_VERSION:-161.0.8206}"
dest="" os="" arch=""
while [ $# -gt 0 ]; do
  case "$1" in
    --os) os="$2"; shift 2 ;;
    --arch) arch="$2"; shift 2 ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) dest="$1"; shift ;;
  esac
done
here="$(cd "$(dirname "$0")" && pwd)"
if [ -z "$dest" ]; then
  if [ -e "$here/easypdf-xfa-helper" ] || [ -e "$here/easypdf-xfa-helper.exe" ]; then dest="$here"
  else echo "usage: $0 PLUGIN_DIR (the plugins/xfa folder of EasyPdf)" >&2; exit 2; fi
fi
[ -d "$dest" ] || { echo "no such folder: $dest" >&2; exit 2; }
if [ -z "$os" ]; then
  case "$(uname -s)" in Linux) os=linux ;; Darwin) os=mac ;; MINGW*|MSYS*|CYGWIN*) os=win ;; *) os=linux ;; esac
fi
if [ -z "$arch" ]; then
  if [ "$os" = win ]; then arch=x64  # the helper is an x64 program
  else case "$(uname -m)" in x86_64|amd64) arch=x64 ;; aarch64|arm64) arch=arm64 ;; i?86) arch=x86 ;; armv7*) arch=arm ;; *) arch=x64 ;; esac
  fi
fi
case "$os" in
  linux) pkg=bblanchon.pdfiumv8.linux; rid="linux-$arch"; lib=libpdfium.so; ghlib="lib/libpdfium.so" ;;
  mac)   pkg=bblanchon.pdfiumv8.macos; rid="osx-$arch";   lib=libpdfium.dylib; ghlib="lib/libpdfium.dylib" ;;
  win)   pkg=bblanchon.pdfiumv8.win32; rid="win-$arch";   lib=pdfium.dll; ghlib="bin/pdfium.dll" ;;
  *) echo "unknown --os $os" >&2; exit 2 ;;
esac
known=""
if [ "$VERSION" = 161.0.8206 ]; then
  case "$pkg" in
    bblanchon.pdfiumv8.linux) known=853034af46b2f032b3ce46bbd7481dfd35392991ba57f62cfd249f49742e661c ;;
    bblanchon.pdfiumv8.win32) known=a3e98623805f6a16614c52fad7b6fd97a329fb12e88a917be9176097fdc7123f ;;
  esac
fi

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/x"
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi; }
# Pulls one member out of a zip (only that member, so the archive's other paths never land anywhere).
unzip_one() {
  if command -v unzip >/dev/null; then unzip -p "$1" "$2" > "$3"
  else python3 -I -c 'import sys,zipfile; open(sys.argv[3],"wb").write(zipfile.ZipFile(sys.argv[1]).read(sys.argv[2]))' "$1" "$2" "$3"; fi
}

url="https://api.nuget.org/v3-flatcontainer/$pkg/$VERSION/$pkg.$VERSION.nupkg"
echo "fetching $url"
if curl -fsSL --retry 2 -o "$tmp/p.nupkg" "$url"; then
  got="$(sha "$tmp/p.nupkg")"
  if [ -n "$known" ] && [ "$got" != "$known" ]; then echo "checksum mismatch ($got): refusing it" >&2; exit 1; fi
  [ -n "$known" ] || echo "note: no known checksum for $VERSION; sha256 $got"
  unzip_one "$tmp/p.nupkg" "runtimes/$rid/native/$lib" "$tmp/x/$lib"
else
  build="${VERSION##*.}"
  gh="https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/$build/pdfium-v8-$os-$arch.tgz"
  echo "NuGet unreachable; fetching $gh"
  curl -fsSL --retry 2 -o "$tmp/p.tgz" "$gh"
  tar -xzf "$tmp/p.tgz" -C "$tmp/x" "$ghlib"
  mv "$tmp/x/$ghlib" "$tmp/x/$lib"
  tar -xzf "$tmp/p.tgz" -C "$tmp/x" LICENSE 2>/dev/null && cp "$tmp/x/LICENSE" "$dest/LICENSE-pdfium.txt" || true
fi
[ -s "$tmp/x/$lib" ] || { echo "the package has no $rid/$lib" >&2; exit 1; }
mv -f "$tmp/x/$lib" "$dest/$lib"
cat > "$dest/PDFIUM-XFA.txt" <<EOF
$lib: PDFium with V8 and XFA, version $VERSION ($rid), from pdfium-binaries
(https://github.com/bblanchon/pdfium-binaries). PDFium: BSD-3-Clause and Apache-2.0;
V8: BSD-3-Clause; packaging: Apache-2.0. Third-party notices: see that project's licenses.
EOF
echo "saved $dest/$lib ($(wc -c < "$dest/$lib") bytes)"
