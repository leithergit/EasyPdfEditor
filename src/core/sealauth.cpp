// EasyPdf Editor - protected seals (use authorisation, 0.7). See easypdf/sealauth.h.
//
// What protects what
//  Enforced by cryptography:
//   - Without the private key of an authorised certificate the seal's look, its TOTP key and its
//     recovery codes cannot be decrypted (the content key is encrypted to each certificate with
//     RSA-OAEP by the sign plugin; AES-256-CTR + HMAC-SHA256 as for templates).
//   - The seal file is signed by its administrator: changing anything in it (validity, people,
//     policy, TOTP key, look) or making a look-alike seal with another key needs the
//     administrator's private key, as long as the administrator's certificate is pinned here.
//   - Each use is a PDF signature by the authorised certificate (any reader can check it); the
//     /EasyPdfSeal record (seal id, authorised person, how the code was given) is signed with it.
//  Checked by this program only (an authorised key holder with a modified program could skip
//  them, since the TOTP key is inside what the key decrypts):
//   - the TOTP / recovery code, the validity dates, the policy "a code once per N minutes";
//   - replay (a code no newer than the last one accepted), the 5-wrong-codes lock-out and the
//     clock check: kept per computer in <dir>/.sealstate, MAC'd with this computer's log key
//     (an edited file is refused; a deleted file starts again from nothing); validity is checked
//     against the later of the clock and the latest time seen, and an expiry once seen stays;
//   - recovery codes are one-time per computer (the file cannot be updated without the
//     administrator's key);
//   - the usage log (seallog.cpp).
//
// Clear info (signed, in the file's trailer), one "key=value" per line:
//   seal=1, id=, name=, from=, until= (0: permanent), digits=, every=, admin=<thumb> <subject>,
//   auth=<thumb> <subject> (one line per authorised certificate)
// Encrypted body: that same text, then totp=<hex>, rsalt=<hex>, rc=<hex> x8, "--", and the
// stamp template text (stampTemplateText) of the look.
//
// State <dir>/.sealstate: "# EasyPdf seal state 1", then per seal
//   <id> <last step> <latest time> <wrong codes> <locked until> <last code time> <key> <recovery mask>
// and "mac=<HMAC-SHA256>" over the lines before it.
#include "easypdf/sealauth.h"

#include <algorithm>
#include <cstring>
#include <map>

#include "easypdf/signature.h"
#include "fileio.h"
#include "internal.h"
#include "stampvault.h"

namespace easypdf {
namespace {
using Bytes = std::vector<uint8_t>;
using vault::wipe;

constexpr int kPeriod = 30, kMaxWrong = 5, kLockSeconds = 300, kClockSlack = 600, kRecoveryCodes = 8;
const char kRecoveryAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";  // Crockford Base32

void wipeStr(std::string& s) {
  if (!s.empty()) wipe(&s[0], s.size());
  s.clear();
}
void wipeBytes(Bytes& b) {
  if (!b.empty()) wipe(b.data(), b.size());
  b.clear();
}
SealStatus fail(std::string* err, SealStatus s, const std::string& msg) {
  if (err) *err = msg;
  return s;
}
std::string hex(const uint8_t* p, size_t n) {
  static const char d[] = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}
bool unhex(const std::string& s, Bytes* out) {
  if (s.size() % 2) return false;
  out->clear();
  for (size_t i = 0; i < s.size(); i += 2) {
    int v = 0;
    for (int k = 0; k < 2; ++k) {
      const char c = s[i + k];
      const int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (x < 0) return false;
      v = v * 16 + x;
    }
    out->push_back(uint8_t(v));
  }
  return true;
}
// A typed code against the expected one, without an early exit on the first different digit.
bool sameCode(const std::string& a, const std::string& b) {
  return a.size() == b.size() && vault::equalConstTime(a.data(), b.data(), a.size());
}
std::string oneLine(std::string s) {
  for (char& c : s)
    if (c == '\n' || c == '\r') c = ' ';
  return s;
}

// ------------------------------------------------------------------ SHA-1 (FIPS 180-4)
// Only for HMAC-SHA-1 in TOTP (what phone apps expect); qpdf's provider has no SHA-1.
void sha1(const uint8_t* a, size_t na, const uint8_t* b, size_t nb, uint8_t out[20]) {
  uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
  const uint64_t bits = uint64_t(na + nb) * 8;
  uint8_t blk[64];
  size_t fill = 0, total = na + nb;
  auto rol = [](uint32_t x, int k) { return (x << k) | (x >> (32 - k)); };
  auto process = [&] {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
      w[i] = uint32_t(blk[4 * i]) << 24 | uint32_t(blk[4 * i + 1]) << 16 | uint32_t(blk[4 * i + 2]) << 8 | blk[4 * i + 3];
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t x[5];
    std::memcpy(x, h, sizeof x);
    for (int i = 0; i < 80; ++i) {
      uint32_t f, k;
      if (i < 20) f = (x[1] & x[2]) | (~x[1] & x[3]), k = 0x5A827999u;
      else if (i < 40) f = x[1] ^ x[2] ^ x[3], k = 0x6ED9EBA1u;
      else if (i < 60) f = (x[1] & x[2]) | (x[1] & x[3]) | (x[2] & x[3]), k = 0x8F1BBCDCu;
      else f = x[1] ^ x[2] ^ x[3], k = 0xCA62C1D6u;
      const uint32_t t = rol(x[0], 5) + f + x[4] + k + w[i];
      x[4] = x[3], x[3] = x[2], x[2] = rol(x[1], 30), x[1] = x[0], x[0] = t;
    }
    for (int i = 0; i < 5; ++i) h[i] += x[i];
    wipe(w, sizeof w);
    wipe(x, sizeof x);
  };
  for (size_t i = 0; i < total; ++i) {
    blk[fill++] = i < na ? a[i] : b[i - na];
    if (fill == 64) process(), fill = 0;
  }
  blk[fill++] = 0x80;
  if (fill > 56) {
    std::memset(blk + fill, 0, 64 - fill);
    process(), fill = 0;
  }
  std::memset(blk + fill, 0, 56 - fill);
  for (int i = 0; i < 8; ++i) blk[56 + i] = uint8_t(bits >> (56 - 8 * i));
  process();
  for (int i = 0; i < 5; ++i)
    for (int k = 0; k < 4; ++k) out[4 * i + k] = uint8_t(h[i] >> (24 - 8 * k));
  wipe(blk, sizeof blk);
}

void hmacSha1(const Bytes& key, const uint8_t* msg, size_t n, uint8_t out[20]) {
  uint8_t k[64] = {0}, pad[64], in[20];
  if (key.size() > 64) sha1(key.data(), key.size(), nullptr, 0, k);
  else if (!key.empty()) std::memcpy(k, key.data(), key.size());
  for (int i = 0; i < 64; ++i) pad[i] = uint8_t(k[i] ^ 0x36);
  sha1(pad, 64, msg, n, in);
  for (int i = 0; i < 64; ++i) pad[i] = uint8_t(k[i] ^ 0x5c);
  sha1(pad, 64, in, 20, out);
  wipe(k, sizeof k);
  wipe(pad, sizeof pad);
  wipe(in, sizeof in);
}

// ------------------------------------------------------------------ DER (bounded reads)
bool tlv(const uint8_t*& p, const uint8_t* end, uint8_t* tag, const uint8_t** val, size_t* len) {
  if (p >= end) return false;
  *tag = *p++;
  if (p >= end) return false;
  size_t n = *p++;
  if (n & 0x80) {
    int k = int(n & 0x7f);
    if (k == 0 || k > 4) return false;
    n = 0;
    while (k--) {
      if (p >= end) return false;
      n = n << 8 | *p++;
    }
  }
  if (size_t(end - p) < n) return false;
  *val = p, *len = n;
  p += n;
  return true;
}

void putUtf8(uint32_t c, std::string* s) {
  if (c < 0x80) *s += char(c);
  else if (c < 0x800) *s += char(0xC0 | c >> 6), *s += char(0x80 | (c & 63));
  else if (c < 0x10000) *s += char(0xE0 | c >> 12), *s += char(0x80 | (c >> 6 & 63)), *s += char(0x80 | (c & 63));
  else *s += char(0xF0 | c >> 18), *s += char(0x80 | (c >> 12 & 63)), *s += char(0x80 | (c >> 6 & 63)), *s += char(0x80 | (c & 63));
}

bool derString(uint8_t tag, const uint8_t* v, size_t n, std::string* out) {
  out->clear();
  switch (tag) {
    case 0x0C: case 0x13: case 0x16: case 0x14:  // UTF8, Printable, IA5, T61 (taken as is)
      out->assign(reinterpret_cast<const char*>(v), n);
      return true;
    case 0x1E:  // BMPString: UTF-16BE
      for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t c = uint32_t(v[i]) << 8 | v[i + 1];
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
          const uint32_t d = uint32_t(v[i + 2]) << 8 | v[i + 3];
          c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
          i += 2;
        }
        putUtf8(c, out);
      }
      return true;
    default: return false;
  }
}

// ------------------------------------------------------------------ Base64 (PEM)
bool base64Decode(const std::string& s, Bytes* out) {
  out->clear();
  uint32_t acc = 0;
  int bits = 0;
  for (char c : s) {
    int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
          : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (c == '=') break;
    if (v < 0) {
      if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
      return false;
    }
    acc = acc << 6 | uint32_t(v), bits += 6;
    if (bits >= 8) out->push_back(uint8_t(acc >> (bits - 8))), bits -= 8;
  }
  return !out->empty();
}

// ------------------------------------------------------------------ info text
std::string infoText(const SealInfo& i) {
  std::string s = "seal=1\nid=" + i.id + "\nname=" + oneLine(i.name) + "\nfrom=" + std::to_string(i.notBefore) +
                  "\nuntil=" + std::to_string(i.notAfter) + "\ndigits=" + std::to_string(i.digits) +
                  "\nevery=" + std::to_string(i.everyMinutes) + "\nadmin=" + i.admin.thumbprint + " " +
                  oneLine(i.admin.subject) + "\n";
  for (const SealCert& c : i.authorized) s += "auth=" + c.thumbprint + " " + oneLine(c.subject) + "\n";
  return s;
}

bool parseInt(const std::string& v, int64_t* out) {
  if (v.empty() || v.size() > 18) return false;  // fits int64_t
  int64_t x = 0;
  for (char c : v) {
    if (c < '0' || c > '9') return false;
    x = x * 10 + (c - '0');
  }
  *out = x;
  return true;
}

bool thumbAndSubject(const std::string& v, SealCert* c) {
  if (v.size() < 64 || (v.size() > 64 && v[64] != ' ')) return false;
  Bytes b;
  if (!unhex(v.substr(0, 64), &b)) return false;
  c->thumbprint = v.substr(0, 64);
  c->subject = v.size() > 65 ? v.substr(65) : std::string();
  return true;
}

bool parseInfo(const std::string& text, SealInfo* i) {
  *i = SealInfo();
  size_t at = 0;
  bool first = true, admin = false;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) return false;
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) return false;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    int64_t n = 0;
    if (first) {
      if (k != "seal" || v != "1") return false;
      first = false;
    } else if (k == "id") {
      Bytes b;
      if (v.size() != 32 || !unhex(v, &b)) return false;
      i->id = v;
    } else if (k == "name") {
      i->name = v;
    } else if (k == "from" || k == "until" || k == "digits" || k == "every") {
      if (!parseInt(v, &n)) return false;
      if (k == "from") i->notBefore = n;
      else if (k == "until") i->notAfter = n;
      else if (k == "digits") i->digits = int(n);
      else i->everyMinutes = int(std::min<int64_t>(n, 100000));
    } else if (k == "admin") {
      if (!thumbAndSubject(v, &i->admin)) return false;
      admin = true;
    } else if (k == "auth") {
      SealCert c;
      if (!thumbAndSubject(v, &c) || i->authorized.size() >= 16) return false;
      i->authorized.push_back(std::move(c));
    }  // other keys: a later version's, ignored
  }
  return !first && admin && i->id.size() == 32 && (i->digits == 6 || i->digits == 8) && !i->authorized.empty();
}

// ------------------------------------------------------------------ local state
struct State {
  int64_t step = 0, latest = 0, wrong = 0, lockedUntil = 0, codeAt = 0, recoveryMask = 0;
  std::string key = "-";  // first 16 hex digits of the certificate that gave the last code
};
using StateMap = std::map<std::string, State>;
const char kStateHead[] = "# EasyPdf seal state 1\n";

std::string statePath(const std::string& dir) { return dir + "/.sealstate"; }

bool stateKey(const std::string& dir, uint8_t key[32]) {
  uint8_t base[32];
  if (!vault::sealLogKey(dir, base)) return false;
  vault::hmacSha256(base, 32, "seal-state 1", 12, key);
  wipe(base, sizeof base);
  return true;
}

std::string stateMac(const uint8_t key[32], const std::string& body) {
  uint8_t m[32];
  vault::hmacSha256(key, 32, body.data(), body.size(), m);
  return hex(m, 32);
}

SealStatus readState(const std::string& dir, StateMap* out, std::string* err) {
  out->clear();
  Bytes raw;
  if (!fileio::readAll(statePath(dir), &raw)) return SealStatus::Ok;  // none yet
  const std::string s(raw.begin(), raw.end());
  const size_t m = s.rfind("mac=");
  uint8_t key[32];
  if (m == std::string::npos || s.compare(0, sizeof kStateHead - 1, kStateHead) != 0 || !stateKey(dir, key))
    return fail(err, SealStatus::StateDamaged, "the seal use record was changed");
  std::string mac = s.substr(m + 4);
  while (!mac.empty() && (mac.back() == '\n' || mac.back() == '\r')) mac.pop_back();
  const std::string want = stateMac(key, s.substr(0, m));
  wipe(key, sizeof key);
  if (mac.size() != 64 || !vault::equalConstTime(mac.data(), want.data(), 64))
    return fail(err, SealStatus::StateDamaged, "the seal use record was changed");
  size_t at = sizeof kStateHead - 1;
  while (at < m) {
    const size_t nl = s.find('\n', at);
    if (nl == std::string::npos || nl > m) break;
    std::vector<std::string> f;
    size_t a = at;
    for (size_t i = at; i <= nl; ++i)
      if (i == nl || s[i] == ' ') f.push_back(s.substr(a, i - a)), a = i + 1;
    at = nl + 1;
    State st;
    if (f.size() != 8 || f[0].size() != 32 || !parseInt(f[1], &st.step) || !parseInt(f[2], &st.latest) ||
        !parseInt(f[3], &st.wrong) || !parseInt(f[4], &st.lockedUntil) || !parseInt(f[5], &st.codeAt) ||
        !parseInt(f[7], &st.recoveryMask))
      return fail(err, SealStatus::StateDamaged, "the seal use record was changed");
    st.key = f[6];
    (*out)[f[0]] = st;
  }
  return SealStatus::Ok;
}

SealStatus writeState(const std::string& dir, const StateMap& m, std::string* err) {
  std::string s = kStateHead;
  for (const auto& [id, st] : m)
    s += id + " " + std::to_string(st.step) + " " + std::to_string(st.latest) + " " + std::to_string(st.wrong) + " " +
         std::to_string(st.lockedUntil) + " " + std::to_string(st.codeAt) + " " + st.key + " " +
         std::to_string(st.recoveryMask) + "\n";
  uint8_t key[32];
  if (!stateKey(dir, key)) return fail(err, SealStatus::WriteFailed, "no key for the seal use record");
  s += "mac=" + stateMac(key, s) + "\n";
  wipe(key, sizeof key);
  if (!fileio::writeReplacing(statePath(dir), Bytes(s.begin(), s.end())))
    return fail(err, SealStatus::WriteFailed, "cannot write the seal use record");
  return SealStatus::Ok;
}

// ------------------------------------------------------------------ recovery codes
std::string normalizeRecovery(const std::string& in) {
  std::string s;
  for (char c : in) {
    if (c == '-' || c == ' ') continue;
    c = char(std::toupper(uint8_t(c)));
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    s += c;
  }
  return s;
}
std::string recoveryHash(const Bytes& salt, const std::string& code) {
  uint8_t h[32];
  vault::hmacSha256(salt.data(), salt.size(), code.data(), code.size(), h);
  std::string out = hex(h, 16);
  wipe(h, sizeof h);
  return out;
}

bool readFileBytes(const std::string& path, Bytes* out) { return fileio::readAll(path, out) && !out->empty(); }

// A key function failed: the key (PIN, card, cancelled) when the plugin has the functions.
SealStatus keyStatus() { return sealKeyFunctions() & kSealDecrypt ? SealStatus::KeyFailed : SealStatus::NoPlugin; }

// The file and its clear part; checks the administrator's signature when `verify`.
SealStatus readSeal(const std::string& path, const std::string& adminsDir, bool verify, Bytes* file,
                    vault::SealFile* sf, SealInfo* info, std::string* err) {
  if (!vault::available()) return fail(err, SealStatus::Unsupported, "built without encryption support");
  if (path.empty() || !readFileBytes(path, file)) return fail(err, SealStatus::NotFound, "no such seal");
  switch (vault::parseSealFile(*file, sf)) {
    case TemplateStatus::Ok: break;
    case TemplateStatus::NotFound: return fail(err, SealStatus::NotFound, "not a protected seal");
    case TemplateStatus::Unsupported: return fail(err, SealStatus::Unsupported, "made by a newer version");
    default: return fail(err, SealStatus::Damaged, "the seal file was changed or damaged");
  }
  if (!parseInfo(sf->info, info) || info->id != hex(sf->id, 16) || certThumbprint(sf->adminDer) != info->admin.thumbprint)
    return fail(err, SealStatus::Damaged, "the seal file was changed or damaged");
  info->admin.der = sf->adminDer;
  Bytes pinned;
  info->adminTrusted = !adminsDir.empty() &&
                       fileio::readAll(adminsDir + "/" + info->admin.thumbprint + ".cer", &pinned) &&
                       pinned == sf->adminDer;
  if (!verify) return SealStatus::Ok;
  if (sf->cms.empty()) return fail(err, SealStatus::Unsigned, "the seal is not signed by an administrator");
  if (!(sealKeyFunctions() & kSealVerifyWith))
    return fail(err, SealStatus::NoPlugin, "the sign plugin is missing or too old");
  std::string e;
  if (!sealVerifyWith(sf->cms, Bytes(file->begin(), file->begin() + long(sf->signedLen)), sf->adminDer, &e))
    return fail(err, SealStatus::BadSignature, "the administrator's signature does not match: " + e);
  info->signatureValid = true;
  return SealStatus::Ok;
}
}  // namespace

// ------------------------------------------------------------------ codes
std::string hotpCode(const Bytes& key, uint64_t counter, int digits, OtpHash h) {
  uint8_t msg[8], mac[32];
  for (int i = 0; i < 8; ++i) msg[i] = uint8_t(counter >> (56 - 8 * i));
  size_t n = 20;
  if (h == OtpHash::Sha1) hmacSha1(key, msg, 8, mac);
  else vault::hmacSha256(key.data(), key.size(), msg, 8, mac), n = 32;
  const int off = mac[n - 1] & 15;
  uint32_t v = (uint32_t(mac[off]) & 0x7f) << 24 | uint32_t(mac[off + 1]) << 16 | uint32_t(mac[off + 2]) << 8 | mac[off + 3];
  wipe(mac, sizeof mac);
  uint32_t mod = 1;
  for (int i = 0; i < digits; ++i) mod *= 10;
  std::string s = std::to_string(v % mod);
  return std::string(size_t(std::max(0, digits - int(s.size()))), '0') + s;
}

std::string totpCode(const Bytes& key, int64_t unixTime, int digits, OtpHash h) {
  return hotpCode(key, uint64_t(unixTime < 0 ? 0 : unixTime / kPeriod), digits, h);
}

std::string base32Encode(const Bytes& d) {
  static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
  std::string s;
  uint32_t acc = 0;
  int bits = 0;
  for (uint8_t b : d) {
    acc = acc << 8 | b, bits += 8;
    while (bits >= 5) s += a[(acc >> (bits - 5)) & 31], bits -= 5;
  }
  if (bits) s += a[(acc << (5 - bits)) & 31];
  return s;
}

bool base32Decode(const std::string& t, Bytes* out) {
  out->clear();
  uint32_t acc = 0;
  int bits = 0;
  for (char c : t) {
    if (c == ' ' || c == '-' || c == '=') continue;
    c = char(std::toupper(uint8_t(c)));
    const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= '2' && c <= '7' ? c - '2' + 26 : -1;
    if (v < 0) return false;
    acc = acc << 5 | uint32_t(v), bits += 5;
    if (bits >= 8) out->push_back(uint8_t(acc >> (bits - 8))), bits -= 8;
  }
  return true;
}

std::string otpauthUri(const std::string& name, const Bytes& secret, int digits) {
  std::string label;
  for (unsigned char c : "EasyPdf Seal:" + name) {  // percent-encode all but unreserved
    if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == ':') label += char(c);
    else {
      static const char d[] = "0123456789ABCDEF";
      label += '%', label += d[c >> 4], label += d[c & 15];
    }
  }
  return "otpauth://totp/" + label + "?secret=" + base32Encode(secret) + "&issuer=EasyPdf&algorithm=SHA1&digits=" +
         std::to_string(digits) + "&period=30";
}

// ------------------------------------------------------------------ certificates
std::string certThumbprint(const Bytes& der) {
  uint8_t h[32];
  vault::sha256(der.data(), der.size(), h);
  return hex(h, 32);
}

std::string certSubject(const Bytes& der) {
  const uint8_t *p = der.data(), *end = der.data() + der.size(), *v;
  size_t n;
  uint8_t tag;
  if (!tlv(p, end, &tag, &v, &n) || tag != 0x30) return {};
  p = v, end = v + n;
  if (!tlv(p, end, &tag, &v, &n) || tag != 0x30) return {};  // tbsCertificate
  p = v, end = v + n;
  if (p < end && *p == 0xA0 && !tlv(p, end, &tag, &v, &n)) return {};  // [0] version
  for (int i = 0; i < 4; ++i)  // serial, signature algorithm, issuer, validity
    if (!tlv(p, end, &tag, &v, &n)) return {};
  if (!tlv(p, end, &tag, &v, &n) || tag != 0x30) return {};  // subject
  std::vector<std::string> parts;
  const uint8_t* q = v;
  const uint8_t* qend = v + n;
  while (q < qend) {
    const uint8_t *set, *seq, *oid, *val;
    size_t ns, nq, no, nv;
    uint8_t t2, t3, t4;
    if (!tlv(q, qend, &tag, &set, &ns) || tag != 0x31) return {};
    const uint8_t* r = set;
    while (r < set + ns) {
      if (!tlv(r, set + ns, &t2, &seq, &nq) || t2 != 0x30) return {};
      const uint8_t* x = seq;
      if (!tlv(x, seq + nq, &t3, &oid, &no) || t3 != 0x06 || !tlv(x, seq + nq, &t4, &val, &nv)) return {};
      static const struct { uint8_t oid; const char* name; } names[] = {
          {3, "CN"}, {10, "O"}, {11, "OU"}, {6, "C"}, {7, "L"}, {8, "ST"}};
      const char* key = nullptr;
      if (no == 3 && oid[0] == 0x55 && oid[1] == 0x04)
        for (const auto& nm : names)
          if (oid[2] == nm.oid) key = nm.name;
      static const uint8_t email[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x01};
      if (no == sizeof email && std::memcmp(oid, email, no) == 0) key = "E";
      std::string s;
      if (key && derString(t4, val, nv, &s)) parts.push_back(std::string(key) + "=" + s);
    }
  }
  std::string out;
  for (auto it = parts.rbegin(); it != parts.rend(); ++it) out += (out.empty() ? "" : ", ") + *it;
  return out;
}

std::string fingerprintText(const std::string& t) {
  std::string s;
  for (size_t i = 0; i < t.size(); ++i) {
    if (i && i % 4 == 0) s += ' ';
    s += char(std::toupper(uint8_t(t[i])));
  }
  return s;
}

bool sealCertOfKey(const std::string& certId, const std::string& pfx, const std::string& password, SealCert* out,
                   std::string* error) {
  Bytes der;
  if (!sealCertDer(certId, pfx, password, &der, error)) return false;
  out->subject = certSubject(der);
  out->thumbprint = certThumbprint(der);
  out->der = std::move(der);
  return true;
}

bool loadSealCert(const std::string& path, const std::string& password, SealCert* out, std::string* error) {
  std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : std::string();
  for (char& c : ext) c = char(std::tolower(uint8_t(c)));
  if (ext == ".pfx" || ext == ".p12") return sealCertOfKey(std::string(), path, password, out, error);
  Bytes b;
  if (!readFileBytes(path, &b) || b.size() > 65536) {
    if (error) *error = "cannot read the certificate file";
    return false;
  }
  const std::string s(b.begin(), b.end());
  const size_t begin = s.find("-----BEGIN CERTIFICATE-----");
  if (begin != std::string::npos) {
    const size_t from = begin + 27, to = s.find("-----END", from);
    if (to == std::string::npos || !base64Decode(s.substr(from, to - from), &b)) b.clear();
  }
  out->subject = certSubject(b);
  if (out->subject.empty()) {
    if (error) *error = "not a certificate file";
    return false;
  }
  out->thumbprint = certThumbprint(b);
  out->der = std::move(b);
  return true;
}

// ------------------------------------------------------------------ status
const char* sealStatusText(SealStatus s) {
  switch (s) {
    case SealStatus::Ok: return "ok";
    case SealStatus::NotFound: return "no such protected seal";
    case SealStatus::Damaged: return "the seal file was changed or damaged";
    case SealStatus::Unsupported: return "made by a newer version, or encryption is not available";
    case SealStatus::NoPlugin: return "the sign plugin is missing or too old";
    case SealStatus::Unsigned: return "the seal is not signed by an administrator";
    case SealStatus::BadSignature: return "the administrator's signature does not match the seal";
    case SealStatus::AdminNotTrusted: return "the seal's administrator is not trusted on this computer";
    case SealStatus::NotYetValid: return "the seal is not valid yet";
    case SealStatus::Expired: return "the seal has expired";
    case SealStatus::ClockBack: return "this computer's clock was moved back";
    case SealStatus::LockedOut: return "too many wrong codes: locked for a while";
    case SealStatus::StateDamaged: return "the seal use record on this computer was changed";
    case SealStatus::NotAuthorized: return "this certificate may not use the seal";
    case SealStatus::KeyFailed: return "the key could not open the seal";
    case SealStatus::WrongCode: return "wrong code";
    case SealStatus::CodeUsed: return "this code was already used";
    case SealStatus::WriteFailed: return "cannot write";
  }
  return "";
}

// ------------------------------------------------------------------ creating
SealSecrets::~SealSecrets() {
  wipeBytes(totp);
  for (std::string& r : recovery) wipeStr(r);
}

bool newSealSecrets(SealSecrets* out) {
  out->totp.assign(20, 0);
  if (!vault::randomBytes(out->totp.data(), 20)) return false;
  out->recovery.clear();
  for (int i = 0; i < kRecoveryCodes; ++i) {
    uint8_t r[10];
    if (!vault::randomBytes(r, sizeof r)) return false;
    std::string c;
    for (int k = 0; k < 10; ++k) c += kRecoveryAlphabet[r[k] & 31];  // 5 bits of each byte
    out->recovery.push_back(c.substr(0, 5) + "-" + c.substr(5));
    wipe(r, sizeof r);
    wipeStr(c);
  }
  return true;
}

bool checkSetupCode(const SealSecrets& s, int digits, const std::string& code, int64_t now, int64_t* step) {
  for (int d = -1; d <= 1; ++d) {
    const int64_t st = now / kPeriod + d;
    if (st >= 0 && sameCode(code, hotpCode(s.totp, uint64_t(st), digits))) {
      if (step) *step = st;
      return true;
    }
  }
  return false;
}

std::string sealAdminsDir(const std::string& dir) { return dir + "/admins"; }
std::string sealFile(const std::string& dir, const std::string& name) { return stampTemplatePath(dir, name); }
std::string sealNameOfId(const std::string& dir, const std::string& id) {
  if (id.empty()) return std::string();
  for (const std::string& n : stampTemplateNames(dir)) {
    const StampTemplateInfo i = stampTemplateInfo(dir, n);
    if (i.protectedSeal && i.id == id) return n;
  }
  return std::string();
}

bool trustSealAdmin(const std::string& dir, const SealCert& admin, std::string* error) {
  if (admin.der.empty() || certThumbprint(admin.der) != admin.thumbprint) {
    if (error) *error = "not a certificate";
    return false;
  }
  const std::string d = sealAdminsDir(dir);
  if (!fileio::makeDir(dir) || !fileio::makeDir(d) || !fileio::writeReplacing(d + "/" + admin.thumbprint + ".cer", admin.der)) {
    if (error) *error = "cannot write " + d;
    return false;
  }
  return true;
}

SealStatus createProtectedSeal(const std::string& dir, const NewSeal& s, const SealSecrets& secrets, int64_t usedStep,
                               int64_t now, std::string* idOut, std::string* err) {
  if (!vault::available()) return fail(err, SealStatus::Unsupported, "built without encryption support");
  const std::string path = stampTemplatePath(dir, s.name);
  if (path.empty()) return fail(err, SealStatus::WriteFailed, "invalid seal name");
  if ((s.digits != 6 && s.digits != 8) || s.everyMinutes < 0 || s.everyMinutes > 1440 || secrets.totp.size() != 20 ||
      int(secrets.recovery.size()) != kRecoveryCodes || s.notBefore < 0 || s.notAfter < 0 ||
      (s.notAfter && s.notAfter < s.notBefore))
    return fail(err, SealStatus::WriteFailed, "invalid seal settings");
  if ((sealKeyFunctions() & (kSealCertDer | kSealEncryptTo)) != (kSealCertDer | kSealEncryptTo))
    return fail(err, SealStatus::NoPlugin, "the sign plugin is missing or too old");
  SealInfo info;
  info.name = s.name;
  info.notBefore = s.notBefore ? s.notBefore : now;
  info.notAfter = s.notAfter;
  info.digits = s.digits;
  info.everyMinutes = s.everyMinutes;
  for (const SealCert& c : s.authorized) {
    if (c.der.empty()) return fail(err, SealStatus::WriteFailed, "a certificate is missing");
    SealCert a{{}, c.subject.empty() ? certSubject(c.der) : c.subject, certThumbprint(c.der)};
    if (std::none_of(info.authorized.begin(), info.authorized.end(),
                     [&a](const SealCert& x) { return x.thumbprint == a.thumbprint; }))
      info.authorized.push_back(a);
  }
  if (info.authorized.empty() || info.authorized.size() > 16)
    return fail(err, SealStatus::WriteFailed, "choose 1 to 16 authorised certificates");
  std::string e;
  if (!sealCertOfKey(s.adminCertId, s.adminPfx, s.adminPassword, &info.admin, &e))
    return fail(err, SealStatus::KeyFailed, "the administrator's certificate: " + e);
  uint8_t id[16], share[32];
  if (!vault::randomBytes(id, 16) || !vault::randomBytes(share, 32))
    return fail(err, SealStatus::WriteFailed, "no random numbers");
  info.id = hex(id, 16);
  std::vector<vault::SealWrap> wraps;
  for (const SealCert& c : s.authorized) {
    const std::string t = certThumbprint(c.der);
    if (std::any_of(wraps.begin(), wraps.end(), [&t](const vault::SealWrap& w) { return hex(w.thumb, 32) == t; }))
      continue;
    vault::SealWrap w;
    Bytes tb;
    unhex(t, &tb);
    std::memcpy(w.thumb, tb.data(), 32);
    if (!sealEncryptTo(c.der, Bytes(share, share + 32), &w.enc, &e)) {
      wipe(share, sizeof share);
      return fail(err, SealStatus::KeyFailed, "cannot encrypt to " + c.subject + ": " + e);
    }
    wraps.push_back(std::move(w));
  }
  AnnotProps look = s.look;
  look.templateId = info.id;
  look.rect = {};
  Bytes salt(16);
  if (!vault::randomBytes(salt.data(), 16)) {
    wipe(share, sizeof share);
    return fail(err, SealStatus::WriteFailed, "no random numbers");
  }
  const std::string clear = infoText(info);
  std::string body = clear + "totp=" + hex(secrets.totp.data(), 20) + "\nrsalt=" + hex(salt.data(), 16) + "\n";
  for (const std::string& r : secrets.recovery) {
    std::string n = normalizeRecovery(r);
    body += "rc=" + recoveryHash(salt, n) + "\n";
    wipeStr(n);
  }
  std::string lookText = stampTemplateText(look);
  body += "--\n" + lookText;
  wipeStr(lookText);
  Bytes f, cms;
  const bool built = vault::buildSealFile(id, share, wraps, body, clear, info.admin.der, &f);
  wipe(share, sizeof share);
  wipeStr(body);
  if (!built) return fail(err, SealStatus::WriteFailed, "the seal is too large");
  if (!sealSign(s.adminCertId, s.adminPfx, s.adminPassword, f, &cms, &e))
    return fail(err, SealStatus::KeyFailed, "the administrator could not sign: " + e);
  if (!sealVerifyWith(cms, f, info.admin.der, &e))  // the key really is this certificate's
    return fail(err, SealStatus::BadSignature, "the administrator's key does not match the certificate: " + e);
  vault::appendSealCms(&f, cms);
  if (!fileio::makeDir(dir) || !fileio::writeReplacing(path, f)) return fail(err, SealStatus::WriteFailed, "cannot write " + path);
  if (!trustSealAdmin(dir, info.admin, &e)) return fail(err, SealStatus::WriteFailed, e);
  StateMap m;
  if (readState(dir, &m, nullptr) != SealStatus::Ok) m.clear();  // a changed record is started again
  State& st = m[info.id];
  st.step = std::max<int64_t>(0, usedStep);
  st.latest = now;
  if (writeState(dir, m, &e) != SealStatus::Ok) return fail(err, SealStatus::WriteFailed, e);
  if (idOut) *idOut = info.id;
  return SealStatus::Ok;
}

// ------------------------------------------------------------------ reading
SealStatus readSealInfo(const std::string& file, const std::string& adminsDir, bool verify, SealInfo* out,
                        std::string* err) {
  Bytes f;
  vault::SealFile sf;
  return readSeal(file, adminsDir, verify, &f, &sf, out, err);
}

std::vector<std::string> authorizedKeys(const SealInfo& info, std::string* error) {
  std::vector<std::string> out;
  std::vector<SigningCert> certs;
  if (!listSigningCerts(&certs, error)) return out;
  for (const SigningCert& c : certs) {
    Bytes der;
    if (!c.hasPrivateKey || !sealCertDer(c.id, std::string(), std::string(), &der)) continue;
    const std::string t = certThumbprint(der);
    if (std::any_of(info.authorized.begin(), info.authorized.end(), [&t](const SealCert& a) { return a.thumbprint == t; }))
      out.push_back(c.id);
  }
  return out;
}

// ------------------------------------------------------------------ using
SealSession::~SealSession() {
  wipeStr(totp_);
  wipeStr(recoverySalt_);
  wipeStr(look_.text);
  wipeStr(look_.ringText);
  wipeStr(look_.subText);
}

SealStatus openProtectedSeal(const std::string& dir, const std::string& name, const std::string& certId,
                             const std::string& pfx, const std::string& password, int64_t now, SealSession* out,
                             std::string* err) {
  out->confirmed_ = false;
  out->lockedUntil_ = 0;
  Bytes f;
  vault::SealFile sf;
  SealInfo info;
  SealStatus st = readSeal(stampTemplatePath(dir, name), sealAdminsDir(dir), true, &f, &sf, &info, err);
  if (st != SealStatus::Ok) return st;
  out->info_ = info;
  if (!info.adminTrusted)
    return fail(err, SealStatus::AdminNotTrusted, "the administrator " + info.admin.subject + " is not trusted here");
  StateMap m;
  if ((st = readState(dir, &m, err)) != SealStatus::Ok) return st;
  const State s = m.count(info.id) ? m[info.id] : State();
  if (now + kClockSlack < s.latest) return fail(err, SealStatus::ClockBack, "this computer's clock was moved back");
  const int64_t t = std::max(now, s.latest);
  if (t < info.notBefore) return fail(err, SealStatus::NotYetValid, "the seal is not valid yet");
  if (info.notAfter && t > info.notAfter) {
    if (now > s.latest) {  // an expiry once seen stays: setting the clock back does not undo it
      m[info.id].latest = now;
      std::string we;
      writeState(dir, m, &we);
    }
    return fail(err, SealStatus::Expired, "the seal has expired");
  }
  if (s.lockedUntil > now) {
    out->lockedUntil_ = s.lockedUntil;
    return fail(err, SealStatus::LockedOut, "too many wrong codes");
  }
  SealCert key;
  std::string e;
  if (!sealCertOfKey(certId, pfx, password, &key, &e)) return fail(err, keyStatus(), e);
  const auto who = std::find_if(info.authorized.begin(), info.authorized.end(),
                                [&key](const SealCert& a) { return a.thumbprint == key.thumbprint; });
  const auto wrap = std::find_if(sf.wraps.begin(), sf.wraps.end(),
                                 [&key](const vault::SealWrap& w) { return hex(w.thumb, 32) == key.thumbprint; });
  if (who == info.authorized.end() || wrap == sf.wraps.end())
    return fail(err, SealStatus::NotAuthorized, key.subject + " is not authorised to use this seal");
  Bytes share;
  if (!sealDecrypt(certId, pfx, password, wrap->enc, &share, &e)) return fail(err, keyStatus(), e);
  std::string body;
  const bool opened = share.size() == 32 && vault::openSealBody(f, share.data(), &body);
  wipeBytes(share);
  if (!opened) return fail(err, SealStatus::Damaged, "the seal file was changed or damaged");
  // body: the clear info again, the secrets, "--", the look
  const size_t sep = body.find("\n--\n");
  bool good = sep != std::string::npos && body.compare(0, sf.info.size(), sf.info) == 0;
  Bytes totp, salt;
  std::vector<std::string> rc;
  if (good) {
    size_t at = sf.info.size();
    while (good && at < sep + 1) {
      const size_t nl = body.find('\n', at), eq = body.find('=', at);
      const std::string k = eq < nl ? body.substr(at, eq - at) : std::string();
      std::string v = eq < nl ? body.substr(eq + 1, nl - eq - 1) : std::string();
      at = nl + 1;
      Bytes b;
      if (k == "totp") good = unhex(v, &totp) && totp.size() >= 10;
      else if (k == "rsalt") good = unhex(v, &salt) && salt.size() == 16;
      else if (k == "rc") {
        good = unhex(v, &b) && b.size() == 16;
        rc.push_back(v);
      }
      else good = false;
      wipeBytes(b);
      wipeStr(v);  // the TOTP key in hex
    }
    std::string lookText = body.substr(sep + 4);
    good = good && !totp.empty() && rc.size() <= 32 && stampTemplateFromText(lookText, &out->look_) &&
           out->look_.templateId == info.id;
    wipeStr(lookText);
  }
  wipeStr(body);
  if (!good) {
    wipeBytes(totp);
    return fail(err, SealStatus::Damaged, "the seal file was changed or damaged");
  }
  wipeStr(out->totp_);
  out->totp_.assign(totp.begin(), totp.end());
  wipeBytes(totp);
  out->recoverySalt_.assign(salt.begin(), salt.end());
  out->recoveryHashes_ = rc;
  out->authorized_ = who->subject.empty() ? key.subject : who->subject;
  out->needsCode_ = !(info.everyMinutes > 0 && s.codeAt > 0 && now >= s.codeAt &&
                      now - s.codeAt < int64_t(info.everyMinutes) * 60 && s.key == key.thumbprint.substr(0, 16));
  out->keyTag_ = key.thumbprint.substr(0, 16);
  return SealStatus::Ok;
}

SealStatus confirmSealUse(const std::string& dir, SealSession& s, const std::string& code0, int64_t now,
                          std::string* auth, std::string* err) {
  if (s.totp_.empty()) return fail(err, SealStatus::NotFound, "the seal is not open");
  StateMap m;
  SealStatus st = readState(dir, &m, err);
  if (st != SealStatus::Ok) return st;
  State& e = m[s.info_.id];
  if (now + kClockSlack < e.latest) return fail(err, SealStatus::ClockBack, "this computer's clock was moved back");
  if (e.lockedUntil > now) {
    s.lockedUntil_ = e.lockedUntil;
    return fail(err, SealStatus::LockedOut, "too many wrong codes");
  }
  if (s.info_.notAfter && std::max(now, e.latest) > s.info_.notAfter)  // expired since it was opened
    return fail(err, SealStatus::Expired, "the seal has expired");
  std::string code;
  for (char c : code0)
    if (c != ' ') code += c;
  const bool digitsOnly = !code.empty() && std::all_of(code.begin(), code.end(), [](char c) { return c >= '0' && c <= '9'; });
  std::string how;
  bool wrong = false;
  if (code.empty()) {
    const bool recent = s.info_.everyMinutes > 0 && e.codeAt > 0 && now >= e.codeAt &&
                        now - e.codeAt < int64_t(s.info_.everyMinutes) * 60 && e.key == s.keyTag_;
    if (!recent) return fail(err, SealStatus::WrongCode, "enter the code");
    how = "totp-recent";
  } else if (digitsOnly && int(code.size()) == s.info_.digits) {
    Bytes key(s.totp_.begin(), s.totp_.end());
    int64_t hit = -1;
    for (int d = 1; d >= -1; --d) {
      const int64_t step = now / kPeriod + d;
      if (step >= 0 && sameCode(hotpCode(key, uint64_t(step), s.info_.digits), code)) hit = step;
      if (hit >= 0) break;
    }
    wipeBytes(key);
    if (hit < 0) wrong = true;
    else if (hit <= e.step) return fail(err, SealStatus::CodeUsed, "this code was already used; wait for the next one");
    else e.step = hit, e.codeAt = now, e.key = s.keyTag_, how = "totp";
  } else {
    std::string n = normalizeRecovery(code);
    const std::string h = n.size() == 10 ? recoveryHash(Bytes(s.recoverySalt_.begin(), s.recoverySalt_.end()), n) : "";
    wipeStr(n);
    int at = -1;
    for (size_t i = 0; i < s.recoveryHashes_.size() && !h.empty(); ++i)
      if (vault::equalConstTime(s.recoveryHashes_[i].data(), h.data(), 32)) at = int(i);
    if (at < 0) wrong = true;
    else if (e.recoveryMask & (int64_t(1) << at)) return fail(err, SealStatus::CodeUsed, "this recovery code was already used");
    else e.recoveryMask |= int64_t(1) << at, how = "recovery";
  }
  SealStatus result = SealStatus::Ok;
  if (wrong) {
    result = SealStatus::WrongCode;
    if (++e.wrong >= kMaxWrong) {
      e.wrong = 0;
      e.lockedUntil = now + kLockSeconds;
      s.lockedUntil_ = e.lockedUntil;
      result = SealStatus::LockedOut;
    }
  } else {
    e.wrong = 0;
    e.latest = std::max(e.latest, now);
  }
  std::string we;
  if (writeState(dir, m, &we) != SealStatus::Ok) return fail(err, SealStatus::WriteFailed, we);
  if (result != SealStatus::Ok)
    return fail(err, result, result == SealStatus::LockedOut ? "too many wrong codes" : "wrong code");
  s.confirmed_ = true;
  if (auth) *auth = how;
  return SealStatus::Ok;
}

}  // namespace easypdf
