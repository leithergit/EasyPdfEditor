// A stand-in for the sign plugin's EpSignApi (tests only, feature_tests and gui_tests), so the
// protected-seal code runs without real keys: three "certificates" (real DER structure, fake key)
// whose private key is a hash of their name. encryptTo/decrypt XOR with a per-key stream, sign
// is an HMAC; good enough to run every path of the wraps, the admin signature and signPdf.
// Install with easypdf::setSignApiForTests(&mockSign::api()).
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../src/plugin/easypdf_plugin.h"
#include "easypdf/signature.h"
#include "stampvault.h"

namespace mockSign {
using Bytes = std::vector<uint8_t>;

struct Key {
  const char* id;       // certId
  const char* cn;
  const char* org;
};
inline const Key kKeys[] = {{"mock:alice", "Alice Example", "Example Works Ltd"},
                            {"mock:bob", "Bob Example", "Example Works Ltd"},
                            {"mock:carol", "Carol Example", "Another Example Co"}};
constexpr int kCount = 3;

inline int& decryptCalls() {
  static int n = 0;
  return n;
}
inline bool& cancelDecrypt() {  // the user cancels the PIN prompt
  static bool b = false;
  return b;
}
inline bool& keyFunctions() {  // false: an older plugin without the 0.7 functions
  static bool b = true;
  return b;
}

inline void tl(Bytes& out, uint8_t tag, const Bytes& v) {
  out.push_back(tag);
  if (v.size() < 128) out.push_back(uint8_t(v.size()));
  else out.push_back(0x82), out.push_back(uint8_t(v.size() >> 8)), out.push_back(uint8_t(v.size()));
  out.insert(out.end(), v.begin(), v.end());
}
inline Bytes rdn(uint8_t oid, const std::string& value) {  // SET { SEQ { OID 2.5.4.x, UTF8String } }
  Bytes seq, set, out;
  tl(seq, 0x06, Bytes{0x55, 0x04, oid});
  tl(seq, 0x0C, Bytes(value.begin(), value.end()));
  tl(set, 0x30, seq);
  tl(out, 0x31, set);
  return out;
}
// A certificate's DER: Certificate { tbs { [0] v3, serial, alg, issuer, validity, subject, spki }, alg, sig }
inline Bytes der(int k) {
  Bytes name, v, tbs, alg, cert, t;
  Bytes o = rdn(0x0A, kKeys[k].org), c = rdn(0x03, kKeys[k].cn);
  name.insert(name.end(), o.begin(), o.end());
  name.insert(name.end(), c.begin(), c.end());
  Bytes ver;
  tl(ver, 0x02, Bytes{2});
  tl(tbs, 0xA0, ver);
  tl(tbs, 0x02, Bytes{uint8_t(k + 1)});
  tl(alg, 0x06, Bytes{0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B});
  tl(tbs, 0x30, alg);
  tl(tbs, 0x30, name);  // issuer: self-signed
  tl(v, 0x17, Bytes{'2', '6', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z'});
  tl(v, 0x17, Bytes{'3', '6', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z'});
  tl(tbs, 0x30, v);
  tl(tbs, 0x30, name);
  Bytes spki, bits{0};
  for (int i = 0; i < 16; ++i) bits.push_back(uint8_t(k * 31 + i));
  tl(spki, 0x30, alg);
  tl(spki, 0x03, bits);
  tl(tbs, 0x30, spki);
  tl(t, 0x30, tbs);
  tl(t, 0x30, alg);
  tl(t, 0x03, bits);
  tl(cert, 0x30, t);
  return cert;
}
inline std::string subject(int k) { return std::string("CN=") + kKeys[k].cn + ", O=" + kKeys[k].org; }

// certId "mock:<name>", or a "<dir>/<name>.mockpfx" file with password "pw".
inline int keyOf(const char* certId, const char* pfx, const char* password) {
  for (int k = 0; k < kCount; ++k) {
    if (certId && std::strcmp(certId, kKeys[k].id) == 0) return k;
    if (!certId && pfx) {
      const std::string p = pfx, want = std::string(kKeys[k].id + 5) + ".mockpfx";
      if (p.size() >= want.size() && p.compare(p.size() - want.size(), want.size(), want) == 0)
        return password && std::strcmp(password, "pw") == 0 ? k : -2;
    }
  }
  return -1;
}
inline int keyOfDer(const unsigned char* d, size_t n) {
  for (int k = 0; k < kCount; ++k) {
    const Bytes b = der(k);
    if (b.size() == n && std::memcmp(b.data(), d, n) == 0) return k;
  }
  return -1;
}
inline void secret(int k, uint8_t out[32]) {
  const std::string s = std::string("mock private key ") + kKeys[k].id;
  easypdf::vault::sha256(s.data(), s.size(), out);
}
inline void put(EpBuffer* b, const Bytes& v) {
  b->size = v.size();
  b->data = static_cast<unsigned char*>(std::malloc(v.size() ? v.size() : 1));
  if (!v.empty()) std::memcpy(b->data, v.data(), v.size());
}
inline int error(char* err, int n, const char* msg) {
  if (err && n > 0) std::snprintf(err, size_t(n), "%s", msg);
  return 1;
}
inline Bytes mac(int k, const unsigned char* data, size_t n) {
  uint8_t key[32], h[32], m[32];
  secret(k, key);
  easypdf::vault::sha256(data, n, h);
  easypdf::vault::hmacSha256(key, 32, h, 32, m);
  return Bytes(m, m + 32);
}

inline int listCerts(EpCert** certs, int* count, char*, int) {
  *certs = static_cast<EpCert*>(std::calloc(kCount, sizeof(EpCert)));
  for (int k = 0; k < kCount; ++k) {
    static std::string subj[kCount];
    subj[k] = subject(k);
    EpCert& c = (*certs)[k];
    c.id = kKeys[k].id, c.subject = subj[k].c_str(), c.issuer = subj[k].c_str();
    c.notBefore = "2026-01-01T00:00:00Z", c.notAfter = "2036-01-01T00:00:00Z";
    c.hasPrivateKey = 1, c.onHardware = k == 0;
  }
  *count = kCount;
  return 0;
}
inline void freeCerts(EpCert* c, int) { std::free(c); }
// "MOCKCMS1" + u16 DER length + DER + HMAC(key, SHA-256(data))
inline int sign(const char* certId, const char* pfx, const char* pw, const unsigned char* data, size_t n, EpBuffer* cms,
                char* err, int en) {
  const int k = keyOf(certId, pfx, pw);
  if (k == -2) return error(err, en, "wrong password");
  if (k < 0) return error(err, en, "certificate not found");
  const Bytes d = der(k), m = mac(k, data, n);
  Bytes out{'M', 'O', 'C', 'K', 'C', 'M', 'S', '1', uint8_t(d.size() >> 8), uint8_t(d.size())};
  out.insert(out.end(), d.begin(), d.end());
  out.insert(out.end(), m.begin(), m.end());
  put(cms, out);
  return 0;
}
inline int check(const unsigned char* cms, size_t cn, const unsigned char* data, size_t n, EpVerifyInfo* info) {
  std::memset(info, 0, sizeof *info);
  if (cn < 10 || std::memcmp(cms, "MOCKCMS1", 8) != 0) return -1;
  const size_t dl = size_t(cms[8]) << 8 | cms[9];
  if (cn < 10 + dl + 32) return -1;  // a PDF /Contents is padded with zeros
  const int k = keyOfDer(cms + 10, dl);
  if (k < 0) return -1;
  const Bytes m = mac(k, data, n);
  info->signatureValid = std::memcmp(m.data(), cms + 10 + dl, 32) == 0;
  info->certTrusted = 1;
  std::snprintf(info->signer, sizeof info->signer, "%s", subject(k).c_str());
  if (!info->signatureValid) std::snprintf(info->message, sizeof info->message, "mock signature mismatch");
  return k;
}
inline int verify(const unsigned char* cms, size_t cn, const unsigned char* data, size_t n, EpVerifyInfo* info) {
  return check(cms, cn, data, n, info) < 0 ? 1 : 0;
}
inline void freeBuffer(EpBuffer* b) {
  std::free(b->data);
  b->data = nullptr, b->size = 0;
}
inline int certDer(const char* certId, const char* pfx, const char* pw, EpBuffer* out, char* err, int en) {
  const int k = keyOf(certId, pfx, pw);
  if (k == -2) return error(err, en, "wrong password");
  if (k < 0) return error(err, en, "certificate not found");
  put(out, der(k));
  return 0;
}
// tag (k) + in XOR HMAC(secret, "stream")
inline Bytes stream(int k, size_t n) {
  uint8_t key[32], s[32];
  secret(k, key);
  easypdf::vault::hmacSha256(key, 32, "stream", 6, s);
  Bytes out;
  for (size_t i = 0; i < n; ++i) out.push_back(s[i % 32]);
  return out;
}
inline int encryptTo(const unsigned char* d, size_t dn, const unsigned char* in, size_t n, EpBuffer* out, char* err,
                     int en) {
  const int k = keyOfDer(d, dn);
  if (k < 0) return error(err, en, "not a certificate");
  if (n > 190) return error(err, en, "too long");
  Bytes s = stream(k, n), o{uint8_t('A' + k)};
  for (size_t i = 0; i < n; ++i) o.push_back(uint8_t(in[i] ^ s[i]));
  put(out, o);
  return 0;
}
inline int decrypt(const char* certId, const char* pfx, const char* pw, const unsigned char* in, size_t n, EpBuffer* out,
                   char* err, int en) {
  ++decryptCalls();
  if (cancelDecrypt()) return error(err, en, "signing was cancelled");
  const int k = keyOf(certId, pfx, pw);
  if (k == -2) return error(err, en, "wrong password");
  if (k < 0) return error(err, en, "certificate not found");
  if (n < 1 || in[0] != 'A' + k) return error(err, en, "the key does not fit");
  Bytes s = stream(k, n - 1), o;
  for (size_t i = 1; i < n; ++i) o.push_back(uint8_t(in[i] ^ s[i - 1]));
  put(out, o);
  return 0;
}
inline int verifyWith(const unsigned char* cms, size_t cn, const unsigned char* data, size_t n, const unsigned char* d,
                      size_t dn, EpVerifyInfo* info) {
  const int k = check(cms, cn, data, n, info);
  if (k < 0) return 1;
  if (keyOfDer(d, dn) != k) {
    info->signatureValid = 0;
    std::snprintf(info->message, sizeof info->message, "signed by another certificate");
  }
  return 0;
}

inline const EpSignApi& api() {
  static EpSignApi a = {listCerts, freeCerts, sign, verify, freeBuffer, certDer, encryptTo, decrypt, verifyWith, nullptr};
  static EpSignApi old = {listCerts, freeCerts, sign, verify, freeBuffer, nullptr, nullptr, nullptr, nullptr, nullptr};
  return keyFunctions() ? a : old;
}
}  // namespace mockSign
