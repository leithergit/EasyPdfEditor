#!/usr/bin/env bash
# Package EasyPdf Editor for macOS: dist/EasyPdfEditor.app and EasyPdfEditor-<ver>-mac.dmg.
# Needs Homebrew qt (macdeployqt). Not yet tested on a Mac: see docs/BUILD.md.
# Usage: scripts/package-macos.sh [build-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=${1:-build}
VER=$(sed -n 's/^project(EasyPdfEditor VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
rm -rf dist/mac && mkdir -p dist/mac
cmake --install "$BUILD" --prefix dist/mac
APP=dist/mac/EasyPdfEditor.app
# Copies Qt frameworks + plugins and the Homebrew dylibs (qpdf, harfbuzz) into the bundle,
# rewrites install names, and ad-hoc signs it. -executable fixes up the CLI as well.
macdeployqt "$APP" -always-overwrite -executable="$APP/Contents/MacOS/easypdf-cli" -dmg
mv dist/mac/EasyPdfEditor.dmg "dist/EasyPdfEditor-$VER-mac.dmg"
du -sh "$APP" "dist/EasyPdfEditor-$VER-mac.dmg"
