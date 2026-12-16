#!/usr/bin/env bash
# Fetch the Mbed TLS sources (Apache-2.0) that the "sign" plugin compiles in on
# Linux and macOS (Windows uses the system's CryptoAPI and needs nothing).
#   scripts/fetch-mbedtls.sh            -> third_party/mbedtls (tag v3.6.8, LTS)
set -euo pipefail
cd "$(dirname "$0")/.."
TAG=${MBEDTLS_TAG:-v3.6.8}
DEST=${MBEDTLS_DEST:-third_party/mbedtls}
if [ -f "$DEST/library/x509_crt.c" ]; then echo "Mbed TLS already in $DEST"; exit 0; fi
git clone --depth 1 -b "$TAG" https://github.com/Mbed-TLS/mbedtls.git "$DEST"
echo "Mbed TLS $TAG in $DEST"
