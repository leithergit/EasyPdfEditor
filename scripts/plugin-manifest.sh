#!/bin/sh
# Writes dist/EasyPdfEditor-<ver>-plugins-<platform>.txt: one line "plugin file size sha256" for each
# plugin archive of that platform in dist/. Help > Plugins reads this list from the GitHub release.
#   scripts/plugin-manifest.sh <version> <platform>      (platform: windows-x64, linux-x86_64, macos-arm64)
set -eu
ver=$1 plat=$2
cd "$(dirname "$0")/../dist"
out="EasyPdfEditor-$ver-plugins-$plat.txt"
echo "# EasyPdf Editor $ver plugins, $plat: plugin file size sha256" > "$out"
for f in EasyPdfEditor-$ver-plugin-*-$plat.*; do
  [ -f "$f" ] || continue
  id=${f#EasyPdfEditor-$ver-plugin-}
  id=${id%%-$plat.*}
  case $id in xfa-engine) id=xfa ;; esac   # the engine unpacks into plugins/xfa
  if command -v sha256sum >/dev/null; then h=$(sha256sum "$f"); else h=$(shasum -a 256 "$f"); fi
  echo "$id $f $(wc -c < "$f" | tr -d ' ') ${h%% *}" >> "$out"
done
cat "$out"
