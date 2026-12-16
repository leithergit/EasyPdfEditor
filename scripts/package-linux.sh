#!/usr/bin/env bash
# Build a portable Linux x86-64 bundle of EasyPdf Editor:
#   dist/EasyPdfEditor-<ver>-linux-x86_64/   (run ./easypdf)
#   dist/EasyPdfEditor-<ver>-linux-x86_64.tar.xz
#
# Usage: scripts/package-linux.sh [build-dir]        (default: build)
#        BUNDLE_QT=0 scripts/package-linux.sh        app only, uses the system's Qt 6
#
# With BUNDLE_QT=1 (default) the Qt, ICU, qpdf and HarfBuzz libraries the
# binaries link against are copied in, plus the xcb platform plugin and the
# input-method plugins (needed for typing Chinese with ibus/fcitx).
# Basic system libraries (glibc, X11/xcb, fontconfig, freetype, GL, dbus) are
# expected on the target, as with any AppImage.
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=${1:-build}
BUNDLE_QT=${BUNDLE_QT:-1}
VER=$(sed -n 's/^project(EasyPdfEditor VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
NAME=EasyPdfEditor-$VER-linux-x86_64
OUT=dist/$NAME
rm -rf "$OUT" "dist/$NAME.tar.xz"
mkdir -p "$OUT"

cmake --install "$BUILD" --prefix "$OUT" --strip >/dev/null
strip --strip-unneeded "$OUT/lib/libpdfium.so" 2>/dev/null || true

cat > "$OUT/easypdf" <<'EOF'
#!/bin/sh
HERE=$(dirname "$(readlink -f "$0")")
export LD_LIBRARY_PATH="$HERE/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
[ -d "$HERE/plugins" ] && export QT_PLUGIN_PATH="$HERE/plugins"
exec "$HERE/bin/EasyPdfEditor" "$@"
EOF
chmod +x "$OUT/easypdf"

if [ "$BUNDLE_QT" = 1 ]; then
  # Use the Qt the build was configured with (Qt6_DIR in the cache), else the system's.
  QTPATHS=qtpaths6
  qtdir=$(sed -n 's/^Qt6_DIR:[A-Z]*=//p' "$BUILD/CMakeCache.txt" 2>/dev/null)
  if [ -n "$qtdir" ] && [ -x "$qtdir/../../../bin/qtpaths" ]; then QTPATHS="$qtdir/../../../bin/qtpaths"; fi
  QTPLUG=$($QTPATHS --query QT_INSTALL_PLUGINS 2>/dev/null || echo /usr/lib/x86_64-linux-gnu/qt6/plugins)
  QTTR=$($QTPATHS --query QT_INSTALL_TRANSLATIONS 2>/dev/null || echo /usr/share/qt6/translations)
  QTLIBS=$($QTPATHS --query QT_INSTALL_LIBS 2>/dev/null || echo /usr/lib/x86_64-linux-gnu)
  mkdir -p "$OUT/plugins/platforms" "$OUT/plugins/platforminputcontexts" "$OUT/plugins/xcbglintegrations" \
           "$OUT/bin/translations"
  cp "$QTPLUG/platforms/libqxcb.so" "$OUT/plugins/platforms/"
  cp "$QTPLUG"/platforminputcontexts/*.so "$OUT/plugins/platforminputcontexts/"
  cp "$QTPLUG"/xcbglintegrations/libqxcb-glx-integration.so "$OUT/plugins/xcbglintegrations/" 2>/dev/null || true
  # QTBASE_QM overrides, for a Qt built without the qttranslations module.
  cp "${QTBASE_QM:-$QTTR/qtbase_zh_CN.qm}" "$OUT/bin/translations/qtbase_zh_CN.qm" 2>/dev/null || true
  # Libraries to carry: Qt, ICU, qpdf (+ its crypto), HarfBuzz subset, double-conversion, md4c, pcre2-16.
  keep='libQt6|libicu|libqpdf|libharfbuzz|libdouble-conversion|libmd4c|libpcre2-16|libb2|libjpeg|libgnutls|libnettle|libhogweed|libgmp|libtasn1|libp11-kit|libunistring|libidn2|libxkbcommon|libxcb-(icccm|image|keysyms|render-util|cursor|xkb)|libgraphite2|libts'
  for f in "$OUT"/bin/* "$OUT"/plugins/*/*.so; do
    [ -x "$f" ] || [ "${f##*.}" = so ] || continue
    { LD_LIBRARY_PATH="$OUT/lib:$QTLIBS" ldd "$f" 2>/dev/null || true; } | awk '/=> \//{print $3}'
  done | sort -u | { grep -E "/($keep)" || true; } | while read -r lib; do
    cp -Ln "$lib" "$OUT/lib/" 2>/dev/null || true
  done
  strip --strip-unneeded "$OUT"/lib/*.so* "$OUT"/plugins/*/*.so 2>/dev/null || true
fi

# Optional plugins: each is a folder of its own next to the program (bin/plugins/<id>),
# found at run time; deleting the folder removes the feature. The app archive leaves them out
# (BUNDLE_PLUGINS=1 keeps them in); each plugin gets its own archive to unpack into the app folder.
# A developer's fetched XFA engine (libpdfium.so in plugins/xfa) is not shipped.
rm -rf "$OUT/lib/easypdf/plugins"
PDIR=bin/plugins
for d in "$BUILD"/plugins/*/; do
  [ -d "$d" ] || continue
  id=$(basename "$d")
  mkdir -p "$OUT/$PDIR/$id"
  cp -r "$d". "$OUT/$PDIR/$id/"
  rm -f "$OUT/$PDIR/$id/libpdfium.so"
  # Build leftovers never ship (a build folder that is also the output folder holds them).
  find "$OUT/$PDIR/$id" \( -name CMakeFiles -o -name '*.a' -o -name '*.o' -o -name '*.cmake' \) -prune \
    -exec rm -rf {} +
  strip --strip-unneeded "$OUT/$PDIR/$id"/*.so 2>/dev/null || true
done
[ -d "$OUT/$PDIR/xfa" ] && cp scripts/fetch-pdfium-xfa.sh "$OUT/$PDIR/xfa/"
exclude=()
[ "${BUNDLE_PLUGINS:-0}" = 1 ] || exclude=(--exclude="$NAME/$PDIR")
tar -C dist "${exclude[@]}" -cJf "dist/$NAME.tar.xz" "$NAME"
for d in "$OUT/$PDIR"/*/; do
  [ -d "$d" ] || continue
  id=$(basename "$d")
  pt=EasyPdfEditor-$VER-plugin-$id-linux-x86_64.tar.xz
  tar -C "$OUT" -cJf "dist/$pt" "$PDIR/$id"
  echo "plugin $id:  $(du -sh "$d" | cut -f1) unpacked, dist/$pt ($(du -h "dist/$pt" | cut -f1))"
done
echo "bundle:    $OUT ($(du -sh "$OUT" | cut -f1))"
# What a start without a file maps from the bundle: the program, the libraries it links and the
# xcb platform plugin with its libraries.
xcb="$OUT/plugins/platforms/libqxcb.so"
startup=$( { for f in "$OUT/bin/EasyPdfEditor" "$xcb"; do
    [ -f "$f" ] || continue
    echo "$f"
    LD_LIBRARY_PATH="$OUT/lib" ldd "$f" 2>/dev/null | awk '/=> /{print $3}'
  done; } | grep "^$OUT/" | xargs -r readlink -f | sort -u | xargs -r stat -c %s | awk '{s += $1} END {print s + 0}')
echo "loaded at start-up (no file): $startup bytes"
echo "  of which: app $(du -ch "$OUT"/bin/EasyPdfEditor "$OUT"/bin/easypdf-cli | tail -1 | cut -f1), PDFium $(du -h "$OUT/lib/libpdfium.so" | cut -f1)"
echo "archive:   dist/$NAME.tar.xz ($(du -h "dist/$NAME.tar.xz" | cut -f1))"
