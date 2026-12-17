#!/bin/sh
# Builds a lean static Tencent ncnn (BSD-3) for the OCR plugin: only the layers
# the PP-OCR models use, no Vulkan, no OpenMP, no pixel helpers, no int8/bf16.
#   plugins/ocr/build-ncnn.sh <ncnn source dir> <install dir> [linux|win]
# x86 keeps the SSE2 base plus AVX and FMA kernels picked at run time (AVX is ~1.9x
# faster than SSE2 alone for +1.4 MB); F16C, AVX-512 and VNNI paths are left out.
# win cross-compiles with the mingw toolchain (/opt/ew/mingw-toolchain.cmake).
# The result is passed to the app's CMake as -DNCNN_DIR=<install dir>.
set -e
SRC=${1:?ncnn source dir}
DEST=${2:?install dir}
PLAT=${3:-linux}
JOBS=${JOBS:-2}
BUILD=${BUILD:-$DEST-build}

# Layers in the PP-OCRv6 tiny det/rec graphs (see the .param files) plus the
# ones ncnn creates internally (Packing, Cast, Flatten, activations of fused convs).
KEEP="BatchNorm BinaryOp Concat Convolution ConvolutionDepthWise Deconvolution ExpandDims
GELU Gemm HardSigmoid HardSwish Input InnerProduct Interp Padding Permute Pooling
Reduction Reshape Sigmoid Softmax Split Squeeze Packing Cast Flatten ReLU Clip Swish"

LAYERS=$(grep -o 'ncnn_add_layer([A-Za-z0-9_]*' "$SRC/src/CMakeLists.txt" | sed 's/ncnn_add_layer(//')
FLAGS=""
for l in $LAYERS; do
  on=OFF
  for k in $KEEP; do [ "$k" = "$l" ] && on=ON; done
  FLAGS="$FLAGS -DWITH_LAYER_$(echo "$l" | tr 'A-Z' 'a-z')=$on"
done

EXTRA=""
CFLAGS="-ffunction-sections -fdata-sections"
if [ "$PLAT" = win ]; then
  EXTRA="-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN:-/opt/ew/mingw-toolchain.cmake}"
  # mingw gcc assumes 16-byte stack alignment for 32-byte AVX spills; make the
  # assembler emit unaligned moves so AVX code cannot fault on Windows.
  CFLAGS="$CFLAGS -Wa,-muse-unaligned-vector-move"
fi

cmake -S "$SRC" -B "$BUILD" -G Ninja $EXTRA -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$DEST" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DCMAKE_C_FLAGS="$CFLAGS" -DCMAKE_CXX_FLAGS="$CFLAGS" \
  -DNCNN_SHARED_LIB=OFF -DNCNN_VULKAN=OFF -DNCNN_OPENMP=OFF -DNCNN_THREADS=ON \
  -DNCNN_SIMPLEOCV=OFF -DNCNN_PIXEL=OFF -DNCNN_PIXEL_ROTATE=OFF -DNCNN_PIXEL_AFFINE=OFF \
  -DNCNN_PIXEL_DRAWING=OFF -DNCNN_C_API=OFF -DNCNN_INT8=OFF -DNCNN_BF16=OFF \
  -DNCNN_WEIGHT_QUANT=OFF -DNCNN_BUILD_TOOLS=OFF -DNCNN_BUILD_EXAMPLES=OFF \
  -DNCNN_BUILD_BENCHMARK=OFF -DNCNN_BUILD_TESTS=OFF -DNCNN_PYTHON=OFF \
  -DNCNN_DISABLE_RTTI=ON -DNCNN_DISABLE_EXCEPTION=ON -DNCNN_STDIO=ON -DNCNN_STRING=ON \
  -DNCNN_F16C=OFF -DNCNN_AVX512=OFF -DNCNN_AVXVNNI=OFF -DNCNN_AVXNECONVERT=OFF -DNCNN_FMA4=OFF -DNCNN_XOP=OFF \
  ${NCNN_ISA_FLAGS:-} $FLAGS
ninja -C "$BUILD" -j"$JOBS" install
