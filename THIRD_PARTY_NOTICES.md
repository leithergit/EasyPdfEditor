# Third-party components

EasyPdf Editor ships with or links against the following components. Their licence
texts must be distributed with the application.

| Component | Licence | Use |
|---|---|---|
| PDFium (https://pdfium.googlesource.com/pdfium) | BSD-3-Clause / Apache-2.0 | PDF rendering and editing engine (shared library) |
| Qt 6 (https://www.qt.io) | LGPL-3.0 (dynamically linked) | User interface |
| qpdf (https://qpdf.sourceforge.io) | Apache-2.0 | Encryption, decryption, stream compression |
| HarfBuzz hb-subset (https://harfbuzz.github.io) | MIT | Subsetting fonts embedded for CJK text |
| QR Code generator library (C) by Project Nayuki (https://www.nayuki.io/page/qr-code-generator-library) | MIT | QR code of a protected seal's TOTP key (third_party/qrcodegen, compiled in) |
| stb_image / stb_image_write (https://github.com/nothings/stb) | Public domain / MIT | Image decoding/encoding |
| Mbed TLS 3.6 (https://github.com/Mbed-TLS/mbedtls) | Apache-2.0 | Digital-signature plugin on Linux/macOS only (plugins/sign, compiled in); Windows uses the system CryptoAPI |
| Glyphless font from Tesseract (https://github.com/tesseract-ocr/tesseract, src/api/pdf_ttf.h) | Apache-2.0 | Invisible font of the OCR text layer (src/core/glyphless_font.h) |
| ncnn (https://github.com/Tencent/ncnn) | BSD-3-Clause | OCR plugin only (plugins/ocr): neural network inference, statically linked |
| PP-OCRv6 tiny det/rec models from PaddleOCR (https://github.com/PaddlePaddle/PaddleOCR), ONNX copies from the onnxocr package (https://github.com/jingsongliujing/OnnxOCR) | Apache-2.0 | OCR plugin only: text detection and recognition models, converted to ncnn format |

Optional plugins (separate folders under `plugins/`, see docs/PLUGINS.md):

| Plugin | Component | Licence | Use |
|---|---|---|---|
| office | stb_image_write (above), own code | Public domain / MIT | PDF -> DOCX/XLSX/PPTX/RTF/HTML/TXT. Office -> PDF calls the Microsoft Office, WPS Office or LibreOffice already on the computer; none of them is shipped |
| xfa | PDFium V8/XFA build from pdfium-binaries (https://github.com/bblanchon/pdfium-binaries), not shipped: downloaded into `plugins/xfa/` by `fetch-pdfium-xfa.*` on request | PDFium BSD-3-Clause / Apache-2.0; V8 BSD-3-Clause; packaging Apache-2.0 | Lays out dynamic XFA forms, in a separate helper process |

PDFium itself bundles FreeType (FTL), libjpeg-turbo, libopenjpeg, libpng, zlib, lcms2 and
abseil; see the LICENSE files shipped inside the pdfium-binaries archive.

Linux bundles built with scripts/package-linux.sh also carry the system copies of ICU
(Unicode licence), GnuTLS and its helpers (LGPL-2.1+), libjpeg-turbo, double-conversion,
md4c, PCRE2 and xkbcommon that Qt and qpdf link against.

The signature plugin's RC2 decryption (for old .pfx files) is written from RFC 2268, whose
PITABLE it uses; no third-party code.
