#!/usr/bin/env bash
# Package a mingw-w64 cross build of EasyPdf Editor into a portable zip.
# Runs on Linux; does by hand what windeployqt does on Windows.
#
#   scripts/package-windows-mingw.sh BUILD_DIR QT_WIN_PREFIX [QTBASE_ZH_QM]
#
# BUILD_DIR      cmake build dir configured with the mingw toolchain
# QT_WIN_PREFIX  install prefix of the Windows (target) Qt, e.g. /opt/qt6.12-win
# QTBASE_ZH_QM   optional qtbase_zh_CN.qm for translated Qt dialogs
#
# Env: CROSS (default x86_64-w64-mingw32), MINGW_RUNTIME_DIRS (extra dirs to
# search for libstdc++-6.dll, libgcc_s_seh-1.dll, libwinpthread-1.dll).
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=${1:?build dir}
QT=${2:?Windows Qt prefix}
QM=${3:-}
CROSS=${CROSS:-x86_64-w64-mingw32}
VERSION=$(sed -n 's/^project(EasyPdfEditor VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
NAME=EasyPdfEditor-${VERSION}-windows-x64
OUT=dist/$NAME
rm -rf "$OUT" "dist/$NAME.zip"
mkdir -p "$OUT/platforms" "$OUT/translations"

cp "$BUILD/EasyPdfEditor.exe" "$BUILD/easypdf-cli.exe" "$BUILD/pdfium.dll" "$OUT/"
# Shared core (EASYPDF_SHARED_CORE, the default for MinGW builds).
[ -f "$BUILD/easypdf-core.dll" ] && cp "$BUILD/easypdf-core.dll" "$OUT/"
for m in Core Gui Widgets PrintSupport; do cp "$QT/bin/Qt6$m.dll" "$OUT/"; done
# Only the Windows platform plugin. No style plugin: the app installs its own
# Fusion-based style before QApplication exists (theme::installStyle), so Qt
# never loads plugins/styles. No image-format plugins: PNG is built into
# Qt Gui and documents are rendered by PDFium.
cp "$QT/plugins/platforms/qwindows.dll" "$OUT/platforms/"
# Optional feature plugins: one folder each in plugins/, used only when present.
for d in "$BUILD"/plugins/*/; do
  [ -d "$d" ] || continue
  id=$(basename "$d"); mkdir -p "$OUT/plugins/$id"; cp -r "$d"* "$OUT/plugins/$id/"
done

# The GCC runtime that Qt and our executables were built against.
gccdir=$(dirname "$($CROSS-g++-posix -print-libgcc-file-name 2>/dev/null || $CROSS-g++ -print-libgcc-file-name)")
for dll in libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll; do
  found=""
  for d in ${MINGW_RUNTIME_DIRS:-} "$gccdir" "/usr/lib/gcc/$CROSS"/*-posix "/usr/$CROSS/lib" "/usr/$CROSS/bin"; do
    if [ -f "$d/$dll" ]; then found="$d/$dll"; break; fi
  done
  [ -n "$found" ] || { echo "cannot find $dll" >&2; exit 1; }
  cp "$found" "$OUT/"
done

# Optional plugins: one folder each, <app>/plugins/<id>/, copied in or deleted as a whole.
# A developer's fetched XFA engine (pdfium.dll in plugins/xfa) is not shipped: users fetch it.
PLUGINS=()
for d in "$BUILD"/plugins/*/; do
  [ -d "$d" ] || continue
  id=$(basename "$d")
  mkdir -p "$OUT/plugins/$id"
  cp -r "$d". "$OUT/plugins/$id/"
  rm -f "$OUT/plugins/$id/pdfium.dll" "$OUT/plugins/$id"/*.a "$OUT/plugins/$id"/*.cmake
  [ "$id" = xfa ] && cp scripts/fetch-pdfium-xfa.ps1 "$OUT/plugins/$id/"
  PLUGINS+=("$id")
done

[ -n "$QM" ] && cp "$QM" "$OUT/translations/qtbase_zh_CN.qm"
cat > "$OUT/qt.conf" <<'EOF'
[Paths]
Plugins = .
Translations = translations
EOF
cp LICENSE THIRD_PARTY_NOTICES.md "$OUT/" 2>/dev/null || true

# Every DLL that an exe or DLL in the package imports must be in the package
# or be part of Windows itself.
missing=$(for f in "$OUT"/*.exe "$OUT"/*.dll "$OUT"/*/*.dll "$OUT"/plugins/*/*.dll "$OUT"/plugins/*/*.exe; do
  [ -f "$f" ] || continue
  $CROSS-objdump -p "$f" | sed -n 's/^\s*DLL Name: //p'
done | sort -u | while read -r d; do
  if [ ! -f "$OUT/$d" ] && ! ls "$OUT/$d" >/dev/null 2>&1; then
    case "${d,,}" in
      kernel32.dll|user32.dll|gdi32.dll|advapi32.dll|shell32.dll|ole32.dll|oleaut32.dll|\
      comdlg32.dll|comctl32.dll|winspool.drv|ws2_32.dll|uxtheme.dll|dwmapi.dll|imm32.dll|\
      winmm.dll|version.dll|mscms.dll|netapi32.dll|userenv.dll|mpr.dll|msvcrt.dll|shlwapi.dll|\
      d3d11.dll|d3d12.dll|dxgi.dll|d2d1.dll|dwrite.dll|setupapi.dll|wtsapi32.dll|\
      authz.dll|crypt32.dll|bcrypt.dll|ncrypt.dll|secur32.dll|iphlpapi.dll|dnsapi.dll|\
      api-ms-win-*|shcore.dll|ntdll.dll|rpcrt4.dll|cfgmgr32.dll|propsys.dll|\
      dcomp.dll|mincore.dll|synchronization.dll|wininet.dll|winhttp.dll) ;;
      *) echo "$d" ;;
    esac
  fi
done)
if [ -n "$missing" ]; then echo "Missing DLLs: $missing" >&2; exit 1; fi
# Delay-loaded DLLs (cmake/DelayLoad.cmake) are not in the import table above;
# their names are in the executable's delay-load stubs.
for d in pdfium.dll easypdf-core.dll Qt6PrintSupport.dll; do
  if grep -aq "$d" "$OUT/EasyPdfEditor.exe" && [ ! -f "$OUT/$d" ]; then
    echo "Missing delay-loaded DLL: $d" >&2; exit 1
  fi
done

# Strip everything (Qt's own DLLs are installed with symbols and debug info):
# fewer bytes to unpack, to read at start-up and for a virus scanner to scan.
find "$OUT" \( -name '*.exe' -o -name '*.dll' \) -exec $CROSS-strip --strip-all {} +
# Report what a start without a file loads before the window appears.
startup=0
for f in EasyPdfEditor.exe Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll libstdc++-6.dll libgcc_s_seh-1.dll \
         libwinpthread-1.dll platforms/qwindows.dll; do
  startup=$((startup + $(stat -c %s "$OUT/$f")))
done
imports=$($CROSS-objdump -p "$OUT/EasyPdfEditor.exe")
for d in pdfium.dll easypdf-core.dll Qt6PrintSupport.dll; do
  if grep -q "DLL Name: $d" <<<"$imports"; then
    startup=$((startup + $(stat -c %s "$OUT/$d")))
  fi
done
# The app zip leaves the plugins out (BUNDLE_PLUGINS=1 keeps them in); each plugin gets its own
# zip holding plugins/<id>/, to unzip into the app folder.
exclude=()
[ "${BUNDLE_PLUGINS:-0}" = 1 ] || exclude=(-x "$NAME/plugins/*")
(cd dist && rm -f "$NAME.zip" && zip -qr9 "$NAME.zip" "$NAME" "${exclude[@]}")
echo "Unpacked: $(du -sb "$OUT" | cut -f1) bytes"
echo "Loaded at start-up (no file): $startup bytes"
for d in "$OUT"/plugins/*/; do [ -d "$d" ] && echo "Plugin $(basename "$d"): $(du -sb "$d" | cut -f1) bytes"; done
echo "Zip:      $(stat -c %s "dist/$NAME.zip") bytes  -> dist/$NAME.zip"
for id in "${PLUGINS[@]}"; do
  pz=EasyPdfEditor-${VERSION}-plugin-$id-windows-x64.zip
  (cd "$OUT" && rm -f "../$pz" && zip -qr9 "../$pz" "plugins/$id")
  echo "Plugin $id: $(du -sb "$OUT/plugins/$id" | cut -f1) bytes unpacked, zip $(stat -c %s "dist/$pz") bytes -> dist/$pz"
done
