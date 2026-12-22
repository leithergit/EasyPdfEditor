#!/usr/bin/env bash
# Build the libraries EasyPdf Editor links on macOS as small static archives, the same
# versions and options as the Windows build: libjpeg-turbo, HarfBuzz (subset only, no
# FreeType/GLib/ICU), qpdf (its own crypto); plus a lean ncnn for the OCR plugin and the
# Mbed TLS sources for the signing plugin. Nothing is installed into the system.
#   scripts/build-macos-deps.sh <prefix>      (default: deps-mac)
# Then configure with -Dqpdf_DIR=<prefix>/lib/cmake/qpdf -DCMAKE_PREFIX_PATH=<prefix>
# -DNCNN_DIR=<prefix>/ncnn -DPKG_CONFIG_EXECUTABLE=/usr/bin/false (see docs/BUILD.md).
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$(pwd)
PREFIX=${1:-deps-mac}
mkdir -p "$PREFIX" && PREFIX=$(cd "$PREFIX" && pwd)
SRC=$PREFIX/src
mkdir -p "$SRC"
JOBS=$(sysctl -n hw.ncpu)
SDK=$(xcrun --show-sdk-path)  # the system zlib; never a Homebrew copy
export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-13.0}
C="-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PREFIX -DCMAKE_OSX_ARCHITECTURES=arm64
   -DCMAKE_OSX_DEPLOYMENT_TARGET=$MACOSX_DEPLOYMENT_TARGET -DCMAKE_POSITION_INDEPENDENT_CODE=ON"

fetch() {  # url sha256 -> unpacked folder in $SRC (prints its path)
  local url=$1 sum=$2 f=$SRC/$(basename "$1")
  [ -f "$f" ] || curl -fsSL -o "$f" "$url"
  echo "$sum  $f" | shasum -a 256 -c - >/dev/null || { echo "checksum mismatch: $f" >&2; exit 1; }
  tar -xf "$f" -C "$SRC"
}

if [ ! -f "$PREFIX/lib/libjpeg.a" ]; then
  fetch https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz \
    "${SHA_JPEG:-9564c72b1dfd1d6fe6274c5f95a8d989b59854575d4bbee44ade7bc17aa9bc93}"
  cmake -S "$SRC/libjpeg-turbo-3.1.0" -B "$SRC/b-jpeg" $C -DWITH_SIMD=OFF -DENABLE_SHARED=OFF \
    -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF
  cmake --build "$SRC/b-jpeg" -j"$JOBS" && cmake --install "$SRC/b-jpeg"
fi

if [ ! -f "$PREFIX/lib/libharfbuzz-subset.a" ]; then
  fetch https://github.com/harfbuzz/harfbuzz/releases/download/10.1.0/harfbuzz-10.1.0.tar.xz \
    "${SHA_HB:-6ce3520f2d089a33cef0fc48321334b8e0b72141f6a763719aaaecd2779ecb82}"
  cmake -S "$SRC/harfbuzz-10.1.0" -B "$SRC/b-hb" $C -DBUILD_SHARED_LIBS=OFF -DHB_BUILD_SUBSET=ON \
    -DHB_HAVE_FREETYPE=OFF -DHB_HAVE_GLIB=OFF -DHB_HAVE_GOBJECT=OFF -DHB_HAVE_ICU=OFF \
    -DHB_HAVE_CORETEXT=OFF -DHB_BUILD_UTILS=OFF -DHB_BUILD_TESTS=OFF \
    -DPKG_CONFIG_EXECUTABLE=/usr/bin/false
  cmake --build "$SRC/b-hb" -j"$JOBS" && cmake --install "$SRC/b-hb"
fi

if [ ! -f "$PREFIX/lib/cmake/qpdf/qpdfConfig.cmake" ]; then
  fetch https://github.com/qpdf/qpdf/releases/download/v11.9.0/qpdf-11.9.0.tar.gz \
    "${SHA_QPDF:-9f5d6335bb7292cc24a7194d281fc77be2bbf86873e8807b85aeccfbff66082f}"
  cmake -S "$SRC/qpdf-11.9.0" -B "$SRC/b-qpdf" $C -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON \
    -DREQUIRE_CRYPTO_NATIVE=ON -DUSE_IMPLICIT_CRYPTO=OFF -DBUILD_DOC=OFF -DINSTALL_EXAMPLES=OFF \
    -DINSTALL_MANUAL=OFF -DLIBJPEG_H_PATH="$PREFIX/include" -DLIBJPEG_LIB_PATH="$PREFIX/lib/libjpeg.a" \
    -DPKG_CONFIG_EXECUTABLE=/usr/bin/false -DZLIB_H_PATH="$SDK/usr/include" -DZLIB_LIB_PATH="$SDK/usr/lib/libz.tbd"
  cmake --build "$SRC/b-qpdf" -j"$JOBS" --target libqpdf
  cmake --install "$SRC/b-qpdf" --component dev
fi

if [ ! -f "$PREFIX/ncnn/lib/cmake/ncnn/ncnnConfig.cmake" ]; then
  NCNN_COMMIT=${NCNN_COMMIT:-767a10e3de2b01d8b52bd070561cdd317a905b34}
  rm -rf "$SRC/ncnn" && git init -q "$SRC/ncnn"
  git -C "$SRC/ncnn" fetch -q --depth 1 https://github.com/Tencent/ncnn.git "$NCNN_COMMIT"
  git -C "$SRC/ncnn" checkout -q FETCH_HEAD
  JOBS=$JOBS BUILD="$SRC/b-ncnn" \
    NCNN_ISA_FLAGS="-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MACOSX_DEPLOYMENT_TARGET" \
    sh "$ROOT/plugins/ocr/build-ncnn.sh" "$SRC/ncnn" "$PREFIX/ncnn" mac
fi

[ -f "$ROOT/third_party/mbedtls/library/x509_crt.c" ] || "$ROOT/scripts/fetch-mbedtls.sh"
echo "macOS dependencies ready in $PREFIX"
