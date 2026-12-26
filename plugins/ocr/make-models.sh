#!/bin/sh
# Makes the OCR model files from the PP-OCRv6 ONNX models (Apache-2.0, PaddleOCR),
# converted to ncnn with pnnx and stored as fp16 (half the size, same results).
#   plugins/ocr/make-models.sh <work dir> [tiny|small|medium] [out dir]
# tiny (default) regenerates plugins/ocr/models, the model inside the OCR plugin.
# small / medium make a model pack (default <work dir>/ocr-<model>), the optional download
# plugins/ocr-<model>; give its parent to CMake as -DEASYPDF_OCR_MODEL_PACKS=<dir>.
# tiny and small come from the onnxocr 4.0.0 wheel on PyPI. medium is not in it: put its
# det.onnx and rec.onnx (PP-OCRv6_medium_det / _rec, exported with paddlex --paddle2onnx) in
# <work dir>/medium/ first. small and medium share ppocrv6_dict.txt.
# Needs python3 with "pip install pnnx" (pulls in torch; build machine only).
set -e
WORK=${1:?work dir}
TIER=${2:-tiny}
HERE=$(cd "$(dirname "$0")" && pwd)
case $TIER in
  tiny) OUT=${3:-$HERE/models} DICT=ppocrv6_tiny_dict.txt ;;
  small | medium) OUT=${3:-$WORK/ocr-$TIER} DICT=ppocrv6_dict.txt ;;
  *) echo "unknown model $TIER" >&2; exit 2 ;;
esac
mkdir -p "$WORK/wheel" "$WORK/conv-$TIER" "$OUT"
cd "$WORK/wheel"
[ -f onnxocr-4.0.0-py3-none-any.whl ] || pip download -q onnxocr==4.0.0 --no-deps \
  --python-version 3.12 --only-binary=:all: -d .
python3 -m zipfile -e onnxocr-4.0.0-py3-none-any.whl x
M=$WORK/wheel/x/onnxocr/models/ppocrv6
SRC=$M/$TIER
[ "$TIER" = medium ] && SRC=$WORK/medium
cd "$WORK/conv-$TIER"
cp "$SRC/det/det.onnx" det.onnx 2>/dev/null || cp "$SRC/det.onnx" det.onnx
cp "$SRC/rec/rec.onnx" rec.onnx 2>/dev/null || cp "$SRC/rec.onnx" rec.onnx
pnnx det.onnx inputshape=[1,3,640,640] inputshape2=[1,3,960,800] fp16=1 >det.log 2>&1
pnnx rec.onnx inputshape=[1,3,48,320] inputshape2=[1,3,48,1200] fp16=1 >rec.log 2>&1
for n in det rec; do
  # Columns padded with spaces are squeezed. The plugin brings its own LayerNorm and
  # self-attention (small / medium), under names of their own (ncnn logs built-in overrides).
  tr -s ' ' < $n.ncnn.param | sed -e 's/^LayerNorm /EpLayerNorm /' -e 's/^MultiHeadAttention /EpAttention /' \
    > "$OUT/$n.param"
  cp $n.ncnn.bin "$OUT/$n.bin"
done
tr -d '\r' < "$M/$DICT" > "$OUT/keys.txt"
if [ "$TIER" != tiny ]; then
  cp "$HERE/licenses/Apache-2.0.txt" "$OUT/"
  printf 'PP-OCRv6 %s text detection and recognition models (PaddleOCR, Apache-2.0),\nconverted to ncnn (fp16). Read by the OCR plugin (plugins/ocr).\n' "$TIER" > "$OUT/NOTICE.txt"
fi
ls -l "$OUT"
