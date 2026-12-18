#!/bin/sh
# Package the XFA engine (PDFium with V8, from the NuGet package bblanchon.PDFiumV8.*) as a
# plugin add-on, so it can be downloaded like the other plugins instead of fetched by script.
# usage: scripts/package-xfa-engine.sh win|linux PACKAGE.nupkg [OUTDIR]
# The package is checked against the same SHA-256 as scripts/fetch-pdfium-xfa.sh.
set -eu
os=$1; nupkg=$2; out=${3:-dist}
ver=$(sed -n 's/^project(EasyPdfEditor VERSION \([0-9.]*\).*/\1/p' "$(dirname "$0")/../CMakeLists.txt")
case $os in
  win)   want=a3e98623805f6a16614c52fad7b6fd97a329fb12e88a917be9176097fdc7123f; member=runtimes/win-x64/native/pdfium.dll; dir=plugins/xfa ;;
  linux) want=853034af46b2f032b3ce46bbd7481dfd35392991ba57f62cfd249f49742e661c; member=runtimes/linux-x64/native/libpdfium.so; dir=bin/plugins/xfa ;;
  *) echo "usage: $0 win|linux PACKAGE.nupkg [OUTDIR]" >&2; exit 2 ;;
esac
got=$(sha256sum "$nupkg" | cut -d' ' -f1)
[ "$got" = "$want" ] || { echo "checksum mismatch ($got): refusing it" >&2; exit 1; }
mkdir -p "$out"; out=$(cd "$out" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir -p "$t/$dir"
python3 -I -c 'import sys,zipfile; open(sys.argv[3],"wb").write(zipfile.ZipFile(sys.argv[1]).read(sys.argv[2]))' "$nupkg" "$member" "$t/$dir/$(basename "$member")"
cat > "$t/$dir/PDFIUM-XFA.txt" <<TXT
$(basename "$member"): PDFium with V8 and XFA, version 161.0.8206, from pdfium-binaries
(https://github.com/bblanchon/pdfium-binaries), NuGet package sha256 $want.
PDFium: BSD-3-Clause and Apache-2.0; V8: BSD-3-Clause; packaging: Apache-2.0.
Unpack this archive into the EasyPdf Editor folder, next to the XFA plugin. Delete this folder's
$(basename "$member") to remove the engine again. Nothing is installed.
TXT
name="EasyPdfEditor-$ver-plugin-xfa-engine"
if [ "$os" = win ]; then
  (cd "$t" && python3 -I -c 'import sys,zipfile,os
z=zipfile.ZipFile(sys.argv[1],"w",zipfile.ZIP_DEFLATED,compresslevel=9)
for r,_,fs in os.walk("plugins"):
  for f in sorted(fs): z.write(os.path.join(r,f))' "$out/$name-windows-x64.zip")
  ls -l "$out/$name-windows-x64.zip"
else
  tar -C "$t" -cJf "$out/$name-linux-x86_64.tar.xz" bin
  ls -l "$out/$name-linux-x86_64.tar.xz"
fi
