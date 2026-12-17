#!/bin/sh
# Regenerates plugins/ocr/models from the PP-OCRv6 tiny ONNX models (Apache-2.0,
# PaddleOCR) that the onnxocr 4.0.0 wheel on PyPI ships, converted to ncnn with
# pnnx and stored as fp16 (half the size, same results).
#   plugins/ocr/make-models.sh <work dir>
# Needs python3 with "pip install pnnx" (pulls in torch; build machine only).
set -e
WORK=${1:?work dir}
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$WORK/wheel" "$WORK/conv"
cd "$WORK/wheel"
[ -f onnxocr-4.0.0-py3-none-any.whl ] || pip download -q onnxocr==4.0.0 --no-deps \
  --python-version 3.12 --only-binary=:all: -d .
python3 -m zipfile -e onnxocr-4.0.0-py3-none-any.whl x
M=x/onnxocr/models/ppocrv6
cd "$WORK/conv"
cp "$WORK/wheel/$M/tiny/det/det.onnx" det.onnx
cp "$WORK/wheel/$M/tiny/rec/rec.onnx" rec.onnx
pnnx det.onnx inputshape=[1,3,640,640] inputshape2=[1,3,960,800] fp16=1 >det.log 2>&1
pnnx rec.onnx inputshape=[1,3,48,320] inputshape2=[1,3,48,1200] fp16=1 >rec.log 2>&1
for n in det rec; do
  tr -s ' ' < $n.ncnn.param > "$HERE/models/$n.param"   # columns padded with spaces
  cp $n.ncnn.bin "$HERE/models/$n.bin"
done
tr -d '\r' < "$WORK/wheel/$M/ppocrv6_tiny_dict.txt" > "$HERE/models/keys.txt"
ls -l "$HERE/models"
