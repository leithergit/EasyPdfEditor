#!/usr/bin/env bash
# Build the Windows x64 version of EasyPdf Editor on Linux with mingw-w64,
# including Qt 6.12.1 and every other dependency from source.
# Tested on Ubuntu 24.04 (mingw-w64 GCC 13, CMake 3.28, Ninja).
#
#   sudo apt install mingw-w64 cmake ninja-build python3 zip git \
#        libxcb*-dev libxkbcommon-x11-dev libfontconfig-dev libcups2-dev   # for the host Qt
#   scripts/cross-build-windows.sh
#
# Steps can be skipped by setting SKIP_DEPS=1, SKIP_QT=1.
# Result: dist/EasyPdfEditor-<version>-windows-x64.zip
#
# PDFium: put a Windows build in $PDFIUM_WIN with bin/pdfium.dll,
# lib/pdfium.dll.lib and include/ (scripts/fetch-pdfium.sh win-x64 does this
# from bblanchon/pdfium-binaries; mingw's linker accepts that import library).
set -euo pipefail
SRC_ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${WORK:-$HOME/easypdf-win}
QT_VERSION=${QT_VERSION:-6.12.1}
JOBS=${JOBS:-$(nproc)}
CROSS=x86_64-w64-mingw32
DEPS=$WORK/deps                 # static zlib, libjpeg, HarfBuzz, qpdf for Windows
QT_HOST=$WORK/qt-$QT_VERSION-linux   # host Qt: moc, rcc, uic, lrelease
QT_WIN=$WORK/qt-$QT_VERSION-win      # target Qt for Windows
PDFIUM_WIN=${PDFIUM_WIN:-$SRC_ROOT/third_party/pdfium-win}
mkdir -p "$WORK/src" "$WORK/build"

TC=$WORK/mingw-toolchain.cmake
cat > "$TC" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_C_COMPILER $CROSS-gcc-posix)
set(CMAKE_CXX_COMPILER $CROSS-g++-posix)
set(CMAKE_RC_COMPILER $CROSS-windres)
set(CMAKE_FIND_ROOT_PATH /usr/$CROSS $DEPS $QT_WIN)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF

clone() {  # clone URL TAG DIR
  [ -d "$WORK/src/$3" ] || git clone -q --depth 1 --branch "$2" "$1" "$WORK/src/$3"
}

# ---------------------------------------------------------------- dependencies
if [ -z "${SKIP_DEPS:-}" ]; then
  clone https://github.com/madler/zlib.git v1.3.1 zlib
  clone https://github.com/libjpeg-turbo/libjpeg-turbo.git 3.1.0 libjpeg-turbo
  clone https://github.com/harfbuzz/harfbuzz.git 10.1.0 harfbuzz
  clone https://github.com/qpdf/qpdf.git v11.9.0 qpdf
  T=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_INSTALL_PREFIX="$DEPS" -DCMAKE_BUILD_TYPE=Release)
  B=$WORK/build
  cmake -S "$WORK/src/zlib" -B "$B/zlib" "${T[@]}" -DZLIB_BUILD_EXAMPLES=OFF
  cmake --build "$B/zlib" -j"$JOBS" && cmake --install "$B/zlib"
  cmake -S "$WORK/src/libjpeg-turbo" -B "$B/jpeg" "${T[@]}" -DWITH_SIMD=OFF \
    -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF
  cmake --build "$B/jpeg" -j"$JOBS" && cmake --install "$B/jpeg"
  cmake -S "$WORK/src/harfbuzz" -B "$B/hb" "${T[@]}" -DBUILD_SHARED_LIBS=OFF -DHB_BUILD_SUBSET=ON \
    -DHB_HAVE_FREETYPE=OFF -DHB_HAVE_GLIB=OFF -DHB_HAVE_ICU=OFF -DHB_BUILD_UTILS=OFF -DHB_BUILD_TESTS=OFF
  cmake --build "$B/hb" -j"$JOBS" && cmake --install "$B/hb"
  # The static libharfbuzz.a is one amalgamated object that already holds a few
  # files that libharfbuzz-subset.a also contains; drop the duplicates so both
  # libraries can be linked statically into one program.
  x=$(mktemp -d)
  (cd "$x" && $CROSS-ar x "$DEPS/lib/libharfbuzz-subset.a" \
    && rm -f hb-static.cc.obj hb-number.cc.obj hb-ot-cff1-table.cc.obj hb-ot-cff2-table.cc.obj \
    && rm -f "$DEPS/lib/libharfbuzz-subset.a" && $CROSS-ar rcs "$DEPS/lib/libharfbuzz-subset.a" ./*.obj)
  rm -r "$x"
  # qpdf's configure checks link against -lAdvapi32; Linux file names are
  # case sensitive and mingw ships libadvapi32.a.
  mkdir -p "$DEPS/lib"
  ln -sf "/usr/$CROSS/lib/libadvapi32.a" "$DEPS/lib/libAdvapi32.a"
  PKG_CONFIG_LIBDIR=$DEPS/lib/pkgconfig cmake -S "$WORK/src/qpdf" -B "$B/qpdf" "${T[@]}" \
    -DCMAKE_LIBRARY_PATH="$DEPS/lib" -DCMAKE_EXE_LINKER_FLAGS="-L$DEPS/lib" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DREQUIRE_CRYPTO_NATIVE=ON \
    -DUSE_IMPLICIT_CRYPTO=OFF -DBUILD_DOC=OFF -DINSTALL_EXAMPLES=OFF -DPKG_CONFIG_EXECUTABLE=/bin/false \
    -DLIBJPEG_H_PATH="$DEPS/include" -DLIBJPEG_LIB_PATH="$DEPS/lib/libjpeg.a" \
    -DZLIB_H_PATH="$DEPS/include" -DZLIB_LIB_PATH="$DEPS/lib/libzlibstatic.a"
  cmake --build "$B/qpdf" -j"$JOBS" --target libqpdf && cmake --install "$B/qpdf" --component dev
fi

# ---------------------------------------------------------------- Qt
if [ -z "${SKIP_QT:-}" ]; then
  for m in qtbase qttools qttranslations; do clone https://github.com/qt/$m.git "v$QT_VERSION" $m; done
  # Qt 6.12.1 uses GetThreadDescription, which mingw-w64 v11 headers do not declare.
  p="$SRC_ROOT/scripts/patches/qtbase-$QT_VERSION-mingw-w64-v11.patch"
  if [ -f "$p" ] && git -C "$WORK/src/qtbase" apply --check "$p" 2>/dev/null; then
    git -C "$WORK/src/qtbase" apply "$p"
  fi
  # Host Qt (Linux): only the tools are needed, plus lrelease from qttools.
  mkdir -p "$WORK/build/qtbase-host" && (cd "$WORK/build/qtbase-host" &&
    "$WORK/src/qtbase/configure" -prefix "$QT_HOST" -release -opensource -confirm-license \
      -nomake tests -nomake examples -no-icu -no-feature-sql -no-openssl &&
    cmake --build . --parallel "$JOBS" && cmake --install .)
  mkdir -p "$WORK/build/qttools-host" && (cd "$WORK/build/qttools-host" &&
    "$QT_HOST/bin/qt-configure-module" "$WORK/src/qttools" -- -DFEATURE_designer=OFF \
      -DFEATURE_assistant=OFF -DFEATURE_qdoc=OFF -DFEATURE_clang=OFF -DFEATURE_qtdiag=OFF \
      -DFEATURE_qtplugininfo=OFF -DFEATURE_pixeltool=OFF -DFEATURE_distancefieldgenerator=OFF \
      -DFEATURE_qtattributionsscanner=OFF -DFEATURE_qev=OFF -DFEATURE_qdbus=OFF &&
    cmake --build . --parallel "$JOBS" && cmake --install .)
  # Target Qt (Windows). Only what EasyPdf uses: Core, Gui, Widgets, PrintSupport.
  # Built lean for start-up (docs/BUILD.md, "启动速度"): optimised for size,
  # no QTimeZone (its CLDR name tables are 4 MB of Qt6Core; QDateTime keeps
  # local time, UTC and offsets), no Hijri/Jalali/Islamic calendars, no Intel
  # CET marks (no effect on Windows), no libstdc++ debug assertions, and unused
  # sections dropped at link time. FreeType stays (0.5 MB): Windows draws text
  # with DirectWrite, but the offscreen platform plugin used for the GUI tests
  # under Wine needs it.
  mkdir -p "$WORK/build/qtbase-win" && (cd "$WORK/build/qtbase-win" &&
    PKG_CONFIG_LIBDIR=/nonexistent "$WORK/src/qtbase/configure" -prefix "$QT_WIN" \
      -xplatform win32-g++ -device-option CROSS_COMPILE=$CROSS- -qt-host-path "$QT_HOST" \
      -release -optimize-size -opensource -confirm-license -nomake tests -nomake examples \
      -no-feature-sql -no-openssl -no-icu -no-opengl -no-dbus -qt-zlib -qt-libpng \
      -qt-libjpeg -qt-freetype -qt-harfbuzz -qt-pcre \
      -no-feature-timezone -no-feature-hijricalendar -no-feature-jalalicalendar \
      -no-feature-islamiccivilcalendar -no-feature-intelcet -no-feature-libstdcpp_assertions \
      -- -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_FIND_ROOT_PATH=/usr/$CROSS \
      -DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections" \
      -DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections" \
      -DCMAKE_SHARED_LINKER_FLAGS="-Wl,--gc-sections" -DCMAKE_MODULE_LINKER_FLAGS="-Wl,--gc-sections" &&
    cmake --build . --parallel "$JOBS" && cmake --install .)
fi

# ---------------------------------------------------------------- EasyPdf
B=$WORK/build/easypdf
PKG_CONFIG_LIBDIR=$DEPS/lib/pkgconfig cmake -S "$SRC_ROOT" -B "$B" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_BUILD_TYPE=Release -DPKG_CONFIG_EXECUTABLE=/bin/false \
  -DCMAKE_PREFIX_PATH="$QT_WIN" -DQT_HOST_PATH="$QT_HOST" \
  -DPDFIUM_DIR="$PDFIUM_WIN" -Dqpdf_DIR="$DEPS/lib/cmake/qpdf"
cmake --build "$B" -j"$JOBS"

QM=$WORK/qtbase_zh_CN.qm
"$QT_HOST/bin/lrelease" -silent "$WORK/src/qttranslations/translations/qtbase_zh_CN.ts" -qm "$QM"
"$SRC_ROOT/scripts/package-windows-mingw.sh" "$B" "$QT_WIN" "$QM"
