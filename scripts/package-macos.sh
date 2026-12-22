#!/usr/bin/env bash
# Package EasyPdf Editor for macOS (Apple chips):
#   dist/EasyPdfEditor-<ver>-macos-arm64.dmg          the app, with Qt inside (macdeployqt)
#   dist/EasyPdfEditor-<ver>-plugin-<id>-macos-arm64.zip  one per plugin: a plugins/<id> folder
#                                                     to put next to EasyPdfEditor.app
# The app is ad-hoc signed only (no Apple developer certificate, not notarized).
# Usage: scripts/package-macos.sh [build-dir] [qtbase_zh_CN.qm]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=${1:-build}
QM=${2:-}
VER=$(sed -n 's/^project(EasyPdfEditor VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
NAME=EasyPdfEditor-$VER-macos-arm64
OUT=dist/mac
rm -rf "$OUT" && mkdir -p "$OUT"
cmake --install "$BUILD" --prefix "$OUT"
APP=$OUT/EasyPdfEditor.app
mkdir -p "$APP/Contents/Resources/translations"
[ -n "$QM" ] && [ -f "$QM" ] && cp "$QM" "$APP/Contents/Resources/translations/"
cp LICENSE THIRD_PARTY_NOTICES.md "$APP/Contents/Resources/"
# Qt frameworks and the cocoa platform plugin into the bundle; -executable fixes up the CLI.
macdeployqt "$APP" -always-overwrite -executable="$APP/Contents/MacOS/easypdf-cli"
# As on Windows: only the platform plugin (the app installs its own Fusion-based style, PNG is
# built into Qt Gui, documents are rendered by PDFium) and only the four Qt modules it links.
for d in "$APP"/Contents/PlugIns/*/; do [ "$(basename "$d")" = platforms ] || rm -rf "$d"; done
find "$APP/Contents/PlugIns/platforms" -type f ! -name libqcocoa.dylib -delete
for f in "$APP"/Contents/Frameworks/Qt*.framework; do
  case $(basename "$f") in QtCore.framework|QtGui.framework|QtWidgets.framework|QtPrintSupport.framework) ;;
    *) rm -rf "$f" ;; esac
done
find "$APP/Contents/Frameworks" -name '*.prl' -delete
find "$APP/Contents/Frameworks" -type d -name Headers -prune -exec rm -rf {} +
# Nothing from Homebrew or the build machine may stay referenced.
bad=$(find "$APP" -type f \( -perm -u+x -o -name '*.dylib' \) -exec otool -L {} \; 2>/dev/null |
      grep -E '/opt/homebrew|/usr/local|/Users/' || true)
[ -z "$bad" ] || { echo "non-bundled libraries referenced:"; echo "$bad"; exit 1; }
strip -x "$APP/Contents/MacOS/EasyPdfEditor" "$APP/Contents/MacOS/easypdf-cli" 2>/dev/null || true
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
# The disk image: the app and a link to /Applications.
rm -rf "$OUT/dmg" && mkdir -p "$OUT/dmg" && cp -R "$APP" "$OUT/dmg/" && ln -s /Applications "$OUT/dmg/Applications"
rm -f "dist/$NAME.dmg"
hdiutil create -volname "EasyPdf Editor $VER" -srcfolder "$OUT/dmg" -fs HFS+ -format UDBZ -ov "dist/$NAME.dmg" >/dev/null
rm -rf "$OUT/dmg"
echo "app:  $(du -sh "$APP" | cut -f1) unpacked, dist/$NAME.dmg ($(du -h "dist/$NAME.dmg" | cut -f1))"
# Plugins: each its own zip, a plugins/<id> folder that goes next to EasyPdfEditor.app.
for d in "$BUILD"/plugins/*/; do
  [ -d "$d" ] || continue
  id=$(basename "$d")
  dst=$OUT/plugins/$id
  mkdir -p "$dst"
  cp -R "$d". "$dst/"
  rm -f "$dst/libpdfium.dylib"  # a developer's fetched XFA engine is not shipped
  find "$dst" \( -name CMakeFiles -o -name '*.a' -o -name '*.o' -o -name '*.cmake' \) -prune -exec rm -rf {} +
  find "$dst" -type f \( -name '*.dylib' -o -perm -u+x \) -exec strip -x {} \; 2>/dev/null || true
  find "$dst" -type f \( -name '*.dylib' -o -perm -u+x \) -exec codesign --force --sign - {} \;
  [ "$id" = xfa ] && cp scripts/fetch-pdfium-xfa.sh "$dst/"
  pz=EasyPdfEditor-$VER-plugin-$id-macos-arm64.zip
  rm -f "dist/$pz"
  (cd "$OUT" && zip -qry -9 "../$pz" "plugins/$id")
  echo "plugin $id: $(du -sh "$dst" | cut -f1) unpacked, dist/$pz ($(du -h "dist/$pz" | cut -f1))"
done
