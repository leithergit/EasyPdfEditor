#!/usr/bin/env bash
# Download a prebuilt PDFium (BSD-3/Apache-2.0) from github.com/bblanchon/pdfium-binaries
# into third_party/pdfium. Usage: scripts/fetch-pdfium.sh [platform]
#   platform: linux-x64 (default on Linux), mac-univ (default on macOS), mac-arm64, mac-x64,
#             win-x64 (for the mingw cross build; set PDFIUM_DEST=third_party/pdfium-win)
# Set PDFIUM_RELEASE=chromium/7350 (for example) to pin a release instead of "latest".
set -euo pipefail
cd "$(dirname "$0")/.."
case "$(uname -s)" in
  Darwin) def=mac-univ ;;
  *) def=linux-$( [ "$(uname -m)" = aarch64 ] && echo arm64 || echo x64 ) ;;
esac
PLAT=${1:-$def}
if [ -n "${PDFIUM_RELEASE:-}" ]; then
  URL="https://github.com/bblanchon/pdfium-binaries/releases/download/${PDFIUM_RELEASE}/pdfium-${PLAT}.tgz"
else
  URL="https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-${PLAT}.tgz"
fi
DEST=${PDFIUM_DEST:-third_party/pdfium}
rm -rf "$DEST" && mkdir -p "$DEST"
echo "Downloading $URL"
curl -fL "$URL" | tar -xz -C "$DEST"
ls "$DEST/include/fpdfview.h" >/dev/null && echo "PDFium ready in $DEST"
