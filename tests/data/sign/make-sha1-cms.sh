#!/usr/bin/env bash
# Regenerates the two SHA-1 CMS signatures by alice.p12 that verifyWith (seal files) must refuse
# (OpenSSL 3 CLI). Both are over the bytes of sha1-signed.txt:
#   sha1-digest.cms   detached, SHA-1 digest
#   sha1-content.cms  adbe.pkcs7.sha1 style: the SHA-1 of the data as content, SHA-256 digest
set -euo pipefail
cd "$(dirname "$0")"
T=$(mktemp -d)
openssl pkcs12 -in alice.p12 -passin pass:test123 -nodes -nocerts -out "$T/key.pem"
openssl pkcs12 -in alice.p12 -passin pass:test123 -nokeys -clcerts -out "$T/cert.pem"
printf 'seal file: EXAMPLE TRADING CO LTD, template tpl-0001' > sha1-signed.txt
openssl cms -sign -binary -md sha1 -in sha1-signed.txt -signer "$T/cert.pem" -inkey "$T/key.pem" -outform DER \
  -out sha1-digest.cms
openssl dgst -sha1 -binary sha1-signed.txt > "$T/digest"
openssl cms -sign -binary -nodetach -md sha256 -in "$T/digest" -signer "$T/cert.pem" -inkey "$T/key.pem" \
  -outform DER -out sha1-content.cms
rm -rf "$T"
