#!/usr/bin/env bash
# Regenerates the test-only certificates and keys in this folder (OpenSSL 3 CLI).
# They are for automated tests only; the passwords are "test123".
#   ca.pem          CN=EasyPdf Test CA (self-signed, RSA 2048), the trust anchor in tests
#   alice.p12       CN=Alice 123, O=Example (RSA 2048) + CA; PBES2/PBKDF2/AES-256, HMAC-SHA256
#   alice-legacy.p12  same key; RC2-40 certificates, 3DES key, HMAC-SHA1 (OpenSSL 1.x style)
#   bob-ec.p12      CN=Bob 456 (ECDSA P-256) + CA; AES-256
#   self.p12        CN=Self Signed 789 (self-signed, not trusted); AES-256
set -euo pipefail
cd "$(dirname "$0")"
T=$(mktemp -d)
days=7300
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/ca.key" -out ca.pem -days $days \
  -subj "/CN=EasyPdf Test CA" -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign"
ext="basicConstraints=CA:FALSE
keyUsage=critical,digitalSignature,nonRepudiation"
echo "$ext" > "$T/ext"
openssl req -newkey rsa:2048 -nodes -keyout "$T/alice.key" -out "$T/alice.csr" -subj "/O=Example/CN=Alice 123"
openssl x509 -req -in "$T/alice.csr" -CA ca.pem -CAkey "$T/ca.key" -CAcreateserial -out "$T/alice.pem" -days $days -extfile "$T/ext"
openssl pkcs12 -export -inkey "$T/alice.key" -in "$T/alice.pem" -certfile ca.pem -out alice.p12 -passout pass:test123
openssl pkcs12 -export -legacy -inkey "$T/alice.key" -in "$T/alice.pem" -certfile ca.pem -out alice-legacy.p12 -passout pass:test123
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout "$T/bob.key" -out "$T/bob.csr" -subj "/CN=Bob 456"
openssl x509 -req -in "$T/bob.csr" -CA ca.pem -CAkey "$T/ca.key" -CAcreateserial -out "$T/bob.pem" -days $days -extfile "$T/ext"
openssl pkcs12 -export -inkey "$T/bob.key" -in "$T/bob.pem" -certfile ca.pem -out bob-ec.p12 -passout pass:test123
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/self.key" -out "$T/self.pem" -days $days -subj "/CN=Self Signed 789"
openssl pkcs12 -export -inkey "$T/self.key" -in "$T/self.pem" -out self.p12 -passout pass:test123
rm -rf "$T" ca.srl
