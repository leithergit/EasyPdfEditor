// Encrypted, machine-bound stamp templates (0.6).
//
// A template copied to another computer (or used by another user account) cannot be opened, and
// a template with a password also needs the password, once per app session.
//
// File "<name>.stamp" (integers little-endian):
//   0   8  magic "EPSTAMP\x1A"
//   8   1  version (1)
//   9   1  flags (0; 1: protected seal, 0.7, see below and sealauth.cpp)
//   10  16 template id (random; the body repeats it as "id=")
//   26  1  number of key wraps (1..8), then per wrap: kind (1), group (1), length (2), data
//       16 CTR nonce
//        4 body length (at most 64 KiB), then the body: the key=value text, AES-256-CTR
//       32 HMAC-SHA256 of everything before it
//
// Keys. Each group (0, 1, ...) has a random 32-byte share; a wrap protects its group's share and
// any one wrap of a group opens it, so a later version can add other kinds (a certificate wrap
// for use authorisation, a second computer) without changing the format. Every group is needed:
//   content key CK = HMAC(share0, "EasyPdf stamp key v1" || share1 || ...)
//   encryption key = HMAC(CK, "enc"), MAC key = HMAC(CK, "mac")   (encrypt-then-MAC)
//   group 0, this computer and account:
//     Windows: DPAPI (CryptProtectData, current user; crypt32.dll is loaded on first use), with
//              the template id as extra entropy.
//     Linux, macOS: <dir>/.key (32 random bytes, mode 0600) mixed by HMAC with the machine id
//              (/etc/machine-id; macOS: gethostuuid) and the uid. The wrap keeps an 8-byte key
//              id, so "made elsewhere" and "damaged" are told apart. Root (or the same user) on
//              the same computer can read the key: this binds templates to a computer, it does
//              not hide them from its administrator.
//   group 1, the optional password: PBKDF2-HMAC-SHA256 over salt || id; the iteration count is
//              measured on the computer that saves (~200 ms) and kept in the wrap.
// A wrap of the machine file or the password: KEK from its secret and a random salt,
//   enc = share XOR HMAC(KEK, "pad"), tag = HMAC(KEK, "tag" || enc)[0..16]
// (a wrong tag: wrong password, or for a matching key id, a damaged file).
//
// Protected seals (0.7, flags 1): group 0 only, opened by certificate wraps (kind 5: SHA-256 of
// the authorised certificate, then the share encrypted to its public key by the sign plugin's
// encryptTo; any one authorised private key opens it). After the MAC a clear trailer:
//        4 info length, info (UTF-8 key=value: validity, authorised people, ...)
//        4 admin certificate length, its DER
//        4 CMS length, CMS: the admin's detached signature over every byte before this length.
// Such a file is never opened as a template (TemplateStatus::ProtectedSeal): sealauth.cpp
// checks the signature, the validity and the code first.
//
// Opened passwords are remembered in memory (the password share, keyed by id and salt) until
// lockStampTemplates() or exit; key buffers are wiped after use.
#include "stampvault.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

#include "easypdf/annotprops.h"
#include "fileio.h"
#include "internal.h"

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDFCryptoProvider.hh>
#endif

#ifdef _WIN32
// windows.h comes with fileio.h. RtlGenRandom (advapi32, already loaded by the core).
extern "C" __declspec(dllimport) BOOLEAN WINAPI SystemFunction036(PVOID buffer, ULONG length);
#else
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#if defined(__APPLE__)
#include <stdlib.h>  // arc4random_buf
#include <uuid/uuid.h>
#else
#include <sys/random.h>
#endif
#endif

namespace easypdf {
namespace vault {
namespace {
std::string g_machineSalt;   // tests only
uint32_t g_iterations = 0;   // tests only
}  // namespace

void setTestHooks(const std::string& machineSalt, uint32_t iterations) {
  g_machineSalt = machineSalt;
  g_iterations = iterations;
}

void wipe(void* p, size_t n) {
  volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
  while (n--) *v++ = 0;
}

bool equalConstTime(const void* a, const void* b, size_t n) {
  const uint8_t *x = static_cast<const uint8_t*>(a), *y = static_cast<const uint8_t*>(b);
  uint8_t d = 0;
  for (size_t i = 0; i < n; ++i) d |= uint8_t(x[i] ^ y[i]);
  return d == 0;
}

bool randomBytes(void* out, size_t n) {
  uint8_t* p = static_cast<uint8_t*>(out);
#ifdef _WIN32
  while (n) {
    ULONG k = ULONG(std::min<size_t>(n, 1u << 20));
    if (!SystemFunction036(p, k)) return false;
    p += k, n -= k;
  }
  return true;
#elif defined(__APPLE__)
  arc4random_buf(p, n);
  return true;
#else
  while (n) {
    ssize_t k = getrandom(p, n, 0);
    if (k < 0) {
      if (errno == EINTR) continue;
      break;  // ENOSYS (very old kernel): /dev/urandom below
    }
    p += k, n -= size_t(k);
  }
  if (!n) return true;
  int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  while (n) {
    ssize_t k = ::read(fd, p, n);
    if (k <= 0) {
      if (k < 0 && errno == EINTR) continue;
      ::close(fd);
      return false;
    }
    p += k, n -= size_t(k);
  }
  ::close(fd);
  return true;
#endif
}

#ifdef EASYPDF_WITH_QPDF
namespace {
class Sha {
 public:
  Sha() : c_(QPDFCryptoProvider::getImpl()) {}
  void hash(const void* a, size_t na, const void* b, size_t nb, uint8_t out[32]) {
    c_->SHA2_init(256);
    if (na) c_->SHA2_update(static_cast<const unsigned char*>(a), na);
    if (nb) c_->SHA2_update(static_cast<const unsigned char*>(b), nb);
    c_->SHA2_finalize();
    std::string d = c_->SHA2_digest();
    std::memcpy(out, d.data(), 32);
    wipe(&d[0], d.size());
  }

 private:
  std::shared_ptr<QPDFCryptoImpl> c_;
};

// HMAC-SHA256 with the padded keys computed once (PBKDF2 calls it per iteration).
class Hmac {
 public:
  Hmac(Sha& sha, const void* key, size_t n) : sha_(sha) {
    uint8_t k[64] = {0};
    if (n > 64) sha.hash(key, n, nullptr, 0, k);
    else if (n) std::memcpy(k, key, n);
    for (int i = 0; i < 64; ++i) ik_[i] = uint8_t(k[i] ^ 0x36), ok_[i] = uint8_t(k[i] ^ 0x5c);
    wipe(k, sizeof k);
  }
  ~Hmac() {
    wipe(ik_, sizeof ik_);
    wipe(ok_, sizeof ok_);
  }
  void mac(const void* m, size_t n, uint8_t out[32]) {  // m may be out
    uint8_t in[32];
    sha_.hash(ik_, 64, m, n, in);
    sha_.hash(ok_, 64, in, 32, out);
    wipe(in, sizeof in);
  }

 private:
  Sha& sha_;
  uint8_t ik_[64], ok_[64];
};

class Aes {
 public:
  explicit Aes(const uint8_t key[32]) : c_(QPDFCryptoProvider::getImpl()) {
    c_->rijndael_init(true, key, 32, false, cbc_);  // ECB: every provider has it (PDF /Perms)
  }
  ~Aes() { c_->rijndael_finalize(); }
  void block(const uint8_t in[16], uint8_t out[16]) {
    uint8_t i[16];
    std::memcpy(i, in, 16);
    c_->rijndael_process(i, out);
  }

 private:
  std::shared_ptr<QPDFCryptoImpl> c_;
  unsigned char cbc_[16] = {0};  // the provider may keep the pointer
};
}  // namespace

bool available() { return true; }

void sha256(const void* data, size_t n, uint8_t out[32]) {
  Sha s;
  s.hash(data, n, nullptr, 0, out);
}

void hmacSha256(const void* key, size_t keyLen, const void* msg, size_t msgLen, uint8_t out[32]) {
  Sha s;
  Hmac(s, key, keyLen).mac(msg, msgLen, out);
}

void pbkdf2Sha256(const void* password, size_t passwordLen, const void* salt, size_t saltLen,
                  uint32_t iterations, uint8_t* out, size_t outLen) {
  Sha sha;
  Hmac h(sha, password, passwordLen);
  std::vector<uint8_t> s(static_cast<const uint8_t*>(salt), static_cast<const uint8_t*>(salt) + saltLen);
  s.resize(saltLen + 4);
  for (uint32_t block = 1; outLen; ++block) {
    s[saltLen] = uint8_t(block >> 24), s[saltLen + 1] = uint8_t(block >> 16);
    s[saltLen + 2] = uint8_t(block >> 8), s[saltLen + 3] = uint8_t(block);
    uint8_t u[32], t[32];
    h.mac(s.data(), s.size(), u);
    std::memcpy(t, u, 32);
    for (uint32_t i = 1; i < iterations; ++i) {
      h.mac(u, 32, u);
      for (int j = 0; j < 32; ++j) t[j] ^= u[j];
    }
    const size_t n = std::min<size_t>(32, outLen);
    std::memcpy(out, t, n);
    out += n, outLen -= n;
    wipe(u, sizeof u);
    wipe(t, sizeof t);
  }
  wipe(s.data(), s.size());
}

void aes256Block(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) { Aes(key).block(in, out); }

void aes256Ctr(const uint8_t key[32], const uint8_t iv[16], uint8_t* data, size_t n) {
  Aes aes(key);
  uint8_t ctr[16], ks[16];
  std::memcpy(ctr, iv, 16);
  for (size_t off = 0; off < n; off += 16) {
    aes.block(ctr, ks);
    const size_t k = std::min<size_t>(16, n - off);
    for (size_t i = 0; i < k; ++i) data[off + i] ^= ks[i];
    for (int i = 15; i >= 0 && ++ctr[i] == 0; --i) {
    }
  }
  wipe(ks, sizeof ks);
  wipe(ctr, sizeof ctr);
}

uint32_t calibratedIterations() {
  if (g_iterations) return g_iterations;
  static std::once_flag once;
  static uint32_t value = 0;
  std::call_once(once, [] {
    const uint32_t probe = 20000;
    uint8_t out[32];
    const auto t0 = std::chrono::steady_clock::now();
    pbkdf2Sha256("probe", 5, "salt", 4, probe, out, sizeof out);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double n = s > 0 ? probe * 0.2 / s : 5e6;
    n = std::min(5e6, std::max(1e5, n));
    value = uint32_t(n / 1000) * 1000;
  });
  return value;
}
#else   // built without qpdf: no templates (they would not be protected)
bool available() { return false; }
void sha256(const void*, size_t, uint8_t out[32]) { std::memset(out, 0, 32); }
void hmacSha256(const void*, size_t, const void*, size_t, uint8_t out[32]) { std::memset(out, 0, 32); }
void pbkdf2Sha256(const void*, size_t, const void*, size_t, uint32_t, uint8_t* out, size_t n) { std::memset(out, 0, n); }
void aes256Block(const uint8_t*, const uint8_t*, uint8_t out[16]) { std::memset(out, 0, 16); }
void aes256Ctr(const uint8_t*, const uint8_t*, uint8_t*, size_t) {}
uint32_t calibratedIterations() { return 100000; }
#endif
}  // namespace vault

// ------------------------------------------------------------------ the template file
namespace {
using vault::wipe;

const uint8_t kMagic[8] = {'E', 'P', 'S', 'T', 'A', 'M', 'P', 0x1A};
constexpr uint8_t kVersion = 1;
// Wrap kinds. 3 is kept for a macOS Keychain wrap; unknown kinds are skipped when reading.
enum : uint8_t { kWrapMachineFile = 1, kWrapDpapi = 2, kWrapPassword = 4, kWrapCertificate = 5 };
constexpr uint8_t kFlagSeal = 1;
constexpr size_t kMaxBody = 65536, kMaxFile = 1 << 20;
constexpr int kMaxGroups = 4, kMaxWraps = 16;
constexpr size_t kMaxTrailerPart = 65536;
constexpr uint32_t kMinIterations = 1000, kMaxIterations = 10000000;
const char kKeyLabel[] = "EasyPdf stamp key v1";

using Key = std::array<uint8_t, 32>;

struct Wrap {
  uint8_t kind = 0, group = 0;
  std::vector<uint8_t> data;
};
struct Header {
  uint8_t id[16] = {0};
  std::vector<Wrap> wraps;
  int groups = 0;
  uint8_t flags = 0;
  size_t nonceAt = 0, bodyAt = 0, bodyLen = 0, macAt = 0, trailerAt = 0;  // trailer: seals only
};

bool fail(std::string* err, const std::string& msg) {
  if (err) *err = msg;
  return false;
}
TemplateStatus status(std::string* err, TemplateStatus s, const std::string& msg) {
  if (err) *err = msg;
  return s;
}

std::string hex(const uint8_t* p, size_t n) {
  static const char d[] = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}
void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x)), v.push_back(uint8_t(x >> 8)); }
void put32(std::vector<uint8_t>& v, uint32_t x) { put16(v, x), put16(v, x >> 16); }
uint32_t get16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t get32(const uint8_t* p) { return get16(p) | get16(p + 2) << 16; }
void append(std::vector<uint8_t>& v, const void* p, size_t n) {
  v.insert(v.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
}

bool isEncrypted(const std::vector<uint8_t>& f) { return f.size() >= 8 && std::memcmp(f.data(), kMagic, 8) == 0; }

TemplateStatus parse(const std::vector<uint8_t>& f, Header* h) {
  if (f.size() < 27 || !isEncrypted(f)) return TemplateStatus::Damaged;
  if (f[8] != kVersion || f[9] > kFlagSeal) return TemplateStatus::Unsupported;
  h->flags = f[9];
  std::memcpy(h->id, &f[10], 16);
  size_t p = 26;
  const int count = f[p++];
  if (count < 1 || count > kMaxWraps) return TemplateStatus::Damaged;
  for (int i = 0; i < count; ++i) {
    if (f.size() - p < 4) return TemplateStatus::Damaged;
    Wrap w;
    w.kind = f[p], w.group = f[p + 1];
    const size_t len = get16(&f[p + 2]);
    p += 4;
    if (f.size() - p < len || w.group >= kMaxGroups) return TemplateStatus::Damaged;
    w.data.assign(f.begin() + long(p), f.begin() + long(p + len));
    p += len;
    h->groups = std::max(h->groups, w.group + 1);
    h->wraps.push_back(std::move(w));
  }
  for (int g = 0; g < h->groups; ++g)  // groups are 0..n-1, none empty
    if (std::none_of(h->wraps.begin(), h->wraps.end(), [g](const Wrap& w) { return w.group == g; }))
      return TemplateStatus::Damaged;
  if (f.size() - p < 20) return TemplateStatus::Damaged;
  h->nonceAt = p;
  h->bodyLen = get32(&f[p + 16]);
  p += 20;
  const bool seal = h->flags & kFlagSeal;
  if (h->bodyLen > kMaxBody || f.size() - p < h->bodyLen + 32 || (!seal && f.size() - p != h->bodyLen + 32))
    return TemplateStatus::Damaged;
  h->bodyAt = p;
  h->macAt = p + h->bodyLen;
  h->trailerAt = h->macAt + 32;
  // A seal has certificate wraps only (one group); a template none.
  for (const Wrap& w : h->wraps)
    if (seal != (w.kind == kWrapCertificate) || (seal && (w.group != 0 || w.data.size() < 33)))
      return TemplateStatus::Damaged;
  return TemplateStatus::Ok;
}

// Passwords opened in this session: the password share by id || salt of its wrap.
class UnlockCache {
 public:
  ~UnlockCache() { clear(); }
  bool get(const std::string& k, uint8_t out[32]) {
    std::lock_guard<std::mutex> l(m_);
    auto it = map_.find(k);
    if (it == map_.end()) return false;
    std::memcpy(out, it->second.data(), 32);
    return true;
  }
  bool has(const std::string& k) {
    std::lock_guard<std::mutex> l(m_);
    return map_.count(k) != 0;
  }
  void put(const std::string& k, const uint8_t share[32]) {
    std::lock_guard<std::mutex> l(m_);
    std::memcpy(map_[k].data(), share, 32);
  }
  void dropId(const uint8_t id[16]) {
    std::lock_guard<std::mutex> l(m_);
    for (auto it = map_.begin(); it != map_.end();)
      if (it->first.compare(0, 16, reinterpret_cast<const char*>(id), 16) == 0) {
        wipe(it->second.data(), 32);
        it = map_.erase(it);
      } else {
        ++it;
      }
  }
  void clear() {
    std::lock_guard<std::mutex> l(m_);
    for (auto& e : map_) wipe(e.second.data(), 32);
    map_.clear();
  }
  int size() {
    std::lock_guard<std::mutex> l(m_);
    return int(map_.size());
  }

 private:
  std::mutex m_;
  std::map<std::string, Key> map_;
};
UnlockCache& unlocked() {
  static UnlockCache c;
  return c;
}
std::string cacheKey(const uint8_t id[16], const uint8_t* salt) {
  return std::string(reinterpret_cast<const char*>(id), 16) + std::string(reinterpret_cast<const char*>(salt), 16);
}

// enc = share ^ HMAC(kek, "pad"), tag = HMAC(kek, "tag" || enc)[0..16]
void shareWrap(const uint8_t kek[32], const uint8_t share[32], uint8_t enc[32], uint8_t tag[16]) {
  uint8_t pad[32], t[35] = {'t', 'a', 'g'};
  vault::hmacSha256(kek, 32, "pad", 3, pad);
  for (int i = 0; i < 32; ++i) enc[i] = uint8_t(share[i] ^ pad[i]);
  std::memcpy(t + 3, enc, 32);
  vault::hmacSha256(kek, 32, t, sizeof t, pad);
  std::memcpy(tag, pad, 16);
  wipe(pad, sizeof pad);
}
bool shareOpen(const uint8_t kek[32], const uint8_t enc[32], const uint8_t tag[16], uint8_t share[32]) {
  uint8_t pad[32], t[35] = {'t', 'a', 'g'};
  std::memcpy(t + 3, enc, 32);
  vault::hmacSha256(kek, 32, t, sizeof t, pad);
  if (!vault::equalConstTime(pad, tag, 16)) return false;
  vault::hmacSha256(kek, 32, "pad", 3, pad);
  for (int i = 0; i < 32; ++i) share[i] = uint8_t(enc[i] ^ pad[i]);
  wipe(pad, sizeof pad);
  return true;
}

// ------------------------------------------------------------------ this computer
#ifdef _WIN32
struct Blob {  // DATA_BLOB
  DWORD cbData;
  BYTE* pbData;
};
using DpapiFn = BOOL(WINAPI*)(Blob*, void*, Blob*, void*, void*, DWORD, Blob*);
constexpr DWORD kUiForbidden = 0x1;  // CRYPTPROTECT_UI_FORBIDDEN

// crypt32.dll from the system folder, loaded the first time a template is used.
DpapiFn dpapiFn(bool protect) {
  static HMODULE dll = [] {
    wchar_t sys[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return HMODULE(nullptr);
    std::wstring p(sys, n);
    p += L"\\crypt32.dll";
    return LoadLibraryW(p.c_str());
  }();
  if (!dll) return nullptr;
  FARPROC f = GetProcAddress(dll, protect ? "CryptProtectData" : "CryptUnprotectData");
  return reinterpret_cast<DpapiFn>(reinterpret_cast<void*>(f));
}

std::vector<uint8_t> dpapiEntropy(const uint8_t id[16]) {
  std::vector<uint8_t> e(kKeyLabel, kKeyLabel + sizeof kKeyLabel);
  append(e, id, 16);
  append(e, vault::g_machineSalt.data(), vault::g_machineSalt.size());
  return e;
}

// Returns false when DPAPI is missing or refuses (another account or computer, or damaged).
bool dpapi(bool protect, const uint8_t id[16], const std::vector<uint8_t>& in, std::vector<uint8_t>* out) {
  DpapiFn fn = dpapiFn(protect);
  if (!fn || in.empty()) return false;
  std::vector<uint8_t> e = dpapiEntropy(id), data = in;
  Blob bin{DWORD(data.size()), data.data()}, ent{DWORD(e.size()), e.data()}, res{0, nullptr};
  wchar_t desc[] = L"EasyPdf stamp template";
  const BOOL ok = protect ? fn(&bin, desc, &ent, nullptr, nullptr, kUiForbidden, &res)
                          : fn(&bin, nullptr, &ent, nullptr, nullptr, kUiForbidden, &res);
  wipe(data.data(), data.size());
  if (!ok || !res.pbData) return false;
  out->assign(res.pbData, res.pbData + res.cbData);
  wipe(res.pbData, res.cbData);
  LocalFree(res.pbData);
  return true;
}
#else
// The machine id: /etc/machine-id (systemd, also on most other Linux), macOS: the host UUID.
std::string machineId() {
#if defined(__APPLE__)
  uuid_t u;
  timespec wait{0, 0};
  if (gethostuuid(u, &wait) == 0) return std::string(reinterpret_cast<const char*>(u), sizeof u);
  return std::string();
#else
  for (const char* path : {"/etc/machine-id", "/var/lib/dbus/machine-id"}) {
    std::vector<uint8_t> b;
    if (!fileio::readAll(path, &b) || b.size() > 256) continue;
    std::string s(b.begin(), b.end());
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ' || s.back() == '\r')) s.pop_back();
    if (!s.empty()) return s;
  }
  return std::string();
#endif
}

// The secret of this computer and account (32 bytes) and its key id. `create`: make <dir>/.key
// when it is not there. False with a reason when the key file is missing or unreadable.
bool machineSecret(const std::string& dir, bool create, uint8_t secret[32], uint8_t kid[8], std::string* why) {
  const std::string path = dir + "/.key";
  std::vector<uint8_t> k;
  if (!fileio::readAll(path, &k)) {
    if (!create) return fail(why, "this computer's template key is missing (" + path + ")");
    uint8_t nk[32];
    if (!vault::randomBytes(nk, sizeof nk)) return fail(why, "no random numbers");
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
      bool ok = ::write(fd, nk, sizeof nk) == ssize_t(sizeof nk);
      ok = ::fsync(fd) == 0 && ok;
      ok = ::close(fd) == 0 && ok;
      if (!ok) {
        wipe(nk, sizeof nk);
        fileio::remove(path);
        return fail(why, "cannot write " + path);
      }
      k.assign(nk, nk + sizeof nk);
    } else if (errno != EEXIST || !fileio::readAll(path, &k)) {  // EEXIST: made at the same time
      wipe(nk, sizeof nk);
      return fail(why, "cannot create " + path);
    }
    wipe(nk, sizeof nk);
  }
  if (k.size() != 32) {
    wipe(k.data(), k.size());
    return fail(why, "this computer's template key is damaged (" + path + ")");
  }
  std::string m(kKeyLabel);
  m += '\0', m += "machine", m += '\0', m += machineId(), m += '\0';
  m += std::to_string(unsigned(getuid())), m += '\0', m += vault::g_machineSalt;
  vault::hmacSha256(k.data(), k.size(), m.data(), m.size(), secret);
  uint8_t full[32];
  vault::hmacSha256(secret, 32, "kid", 3, full);
  std::memcpy(kid, full, 8);
  wipe(k.data(), k.size());
  wipe(full, sizeof full);
  return true;
}

void machineKek(const uint8_t secret[32], const uint8_t id[16], const uint8_t salt[16], uint8_t kek[32]) {
  uint8_t m[12 + 32] = {'m', 'a', 'c', 'h', 'i', 'n', 'e', ' ', 'w', 'r', 'a', 'p'};
  std::memcpy(m + 12, id, 16);
  std::memcpy(m + 28, salt, 16);
  vault::hmacSha256(secret, 32, m, sizeof m, kek);
}
#endif

// The machine wrap of a new file (group 0).
bool makeMachineWrap(const std::string& dir, const uint8_t id[16], const uint8_t share[32], Wrap* w,
                     std::string* err) {
  w->group = 0;
#ifdef _WIN32
  (void)dir;
  w->kind = kWrapDpapi;
  if (!dpapi(true, id, std::vector<uint8_t>(share, share + 32), &w->data))
    return fail(err, "Windows cannot protect the template key (DPAPI)");
  return true;
#else
  w->kind = kWrapMachineFile;
  uint8_t secret[32], kid[8], salt[16], kek[32], enc[32], tag[16];
  if (!machineSecret(dir, true, secret, kid, err)) return false;
  if (!vault::randomBytes(salt, sizeof salt)) {
    wipe(secret, sizeof secret);
    return fail(err, "no random numbers");
  }
  machineKek(secret, id, salt, kek);
  shareWrap(kek, share, enc, tag);
  w->data.clear();
  append(w->data, kid, 8), append(w->data, salt, 16), append(w->data, enc, 32), append(w->data, tag, 16);
  wipe(secret, sizeof secret);
  wipe(kek, sizeof kek);
  return true;
#endif
}

void passwordKek(const std::string& password, const uint8_t id[16], const uint8_t salt[16], uint32_t iterations,
                 uint8_t kek[32]) {
  uint8_t s[32];
  std::memcpy(s, salt, 16);
  std::memcpy(s + 16, id, 16);
  vault::pbkdf2Sha256(password.data(), password.size(), s, sizeof s, iterations, kek, 32);
}

// Opens one wrap into `share`. *remember: the password share to keep for this session.
TemplateStatus openWrap(const std::string& dir, const Header& h, const Wrap& w, const std::string& password,
                        bool useCache, uint8_t share[32], std::string* remember, std::string* err) {
  const uint8_t* d = w.data.data();
  switch (w.kind) {
#ifdef _WIN32
    case kWrapDpapi: {
      (void)dir;
      std::vector<uint8_t> out;
      if (!dpapi(false, h.id, w.data, &out))
        return status(err, TemplateStatus::WrongMachine, "made on another computer or by another user account");
      const bool ok = out.size() == 32;
      if (ok) std::memcpy(share, out.data(), 32);
      wipe(out.data(), out.size());
      return ok ? TemplateStatus::Ok : status(err, TemplateStatus::Damaged, "damaged template key");
    }
#else
    case kWrapMachineFile: {
      if (w.data.size() != 72) return status(err, TemplateStatus::Damaged, "damaged template key");
      uint8_t secret[32], kid[8], kek[32];
      std::string why;
      if (!machineSecret(dir, false, secret, kid, &why)) return status(err, TemplateStatus::WrongMachine, why);
      const bool here = vault::equalConstTime(kid, d, 8);
      machineKek(secret, h.id, d + 8, kek);
      const bool ok = here && shareOpen(kek, d + 24, d + 56, share);
      wipe(secret, sizeof secret);
      wipe(kek, sizeof kek);
      if (ok) return TemplateStatus::Ok;
      return here ? status(err, TemplateStatus::Damaged, "the template file was changed or damaged")
                  : status(err, TemplateStatus::WrongMachine, "made on another computer or by another user account");
    }
#endif
    case kWrapPassword: {
      if (w.data.size() != 68) return status(err, TemplateStatus::Damaged, "damaged template key");
      const uint32_t iterations = get32(d);
      if (iterations < kMinIterations || iterations > kMaxIterations)
        return status(err, TemplateStatus::Damaged, "damaged template key");
      const std::string ck = cacheKey(h.id, d + 4);
      if (useCache && password.empty() && unlocked().get(ck, share)) return TemplateStatus::Ok;
      if (password.empty()) return status(err, TemplateStatus::NeedsPassword, "the template needs its password");
      uint8_t kek[32];
      passwordKek(password, h.id, d + 4, iterations, kek);
      const bool ok = shareOpen(kek, d + 20, d + 52, share);
      wipe(kek, sizeof kek);
      if (!ok) return status(err, TemplateStatus::WrongPassword, "wrong password");
      *remember = ck;
      return TemplateStatus::Ok;
    }
    default:
      return status(err, TemplateStatus::Unsupported, "made by a newer version of EasyPdf Editor");
  }
}

void contentKeys(const std::vector<Key>& shares, uint8_t encKey[32], uint8_t macKey[32]) {
  std::vector<uint8_t> m(kKeyLabel, kKeyLabel + sizeof kKeyLabel - 1);
  for (size_t g = 1; g < shares.size(); ++g) append(m, shares[g].data(), 32);
  uint8_t ck[32];
  vault::hmacSha256(shares[0].data(), 32, m.data(), m.size(), ck);
  vault::hmacSha256(ck, 32, "enc", 3, encKey);
  vault::hmacSha256(ck, 32, "mac", 3, macKey);
  wipe(ck, sizeof ck);
  wipe(m.data(), m.size());
}

// Order of the reasons a group did not open (the most telling one is reported).
int rank(TemplateStatus s) {
  switch (s) {
    case TemplateStatus::Damaged: return 5;
    case TemplateStatus::WrongMachine: return 4;
    case TemplateStatus::WrongPassword: return 3;
    case TemplateStatus::NeedsPassword: return 2;
    default: return 1;
  }
}

// Decrypts an encrypted template file into its key=value text.
TemplateStatus openFile(const std::string& dir, const std::vector<uint8_t>& f, const std::string& password,
                        bool useCache, std::string* body, uint8_t id[16], std::string* err) {
  if (!vault::available()) return status(err, TemplateStatus::Unsupported, "built without encryption support");
  Header h;
  TemplateStatus st = parse(f, &h);
  if (st != TemplateStatus::Ok)
    return status(err, st, st == TemplateStatus::Unsupported ? "made by a newer version of EasyPdf Editor"
                                                             : "the template file was changed or damaged");
  std::vector<Key> shares(size_t(h.groups));
  std::string remember;  // cache key of the password wrap opened with `password`
  int rememberGroup = -1;
  auto wipeShares = [&shares] {
    for (Key& k : shares) wipe(k.data(), 32);
  };
  for (int g = 0; g < h.groups; ++g) {  // group 0 (this computer) first: no password prompt elsewhere
    TemplateStatus worst = TemplateStatus::Unsupported;
    std::string why, msg;
    bool open = false;
    for (const Wrap& w : h.wraps) {
      if (w.group != g) continue;
      std::string ck;
      TemplateStatus ws = openWrap(dir, h, w, password, useCache, shares[size_t(g)].data(), &ck, &msg);
      if (ws == TemplateStatus::Ok) {
        if (!ck.empty()) remember = ck, rememberGroup = g;
        open = true;
        break;
      }
      if (rank(ws) > rank(worst) || why.empty()) worst = ws, why = msg;
    }
    if (!open) {
      wipeShares();
      return status(err, worst, why);
    }
  }
  uint8_t encKey[32], macKey[32], mac[32];
  contentKeys(shares, encKey, macKey);
  vault::hmacSha256(macKey, 32, f.data(), h.macAt, mac);
  const bool good = vault::equalConstTime(mac, &f[h.macAt], 32);
  wipe(macKey, sizeof macKey);
  if (good && rememberGroup >= 0) unlocked().put(remember, shares[size_t(rememberGroup)].data());
  wipeShares();
  if (!good) {
    wipe(encKey, sizeof encKey);
    return status(err, TemplateStatus::Damaged, "the template file was changed or damaged");
  }
  body->assign(f.begin() + long(h.bodyAt), f.begin() + long(h.macAt));
  if (!body->empty()) vault::aes256Ctr(encKey, &f[h.nonceAt], reinterpret_cast<uint8_t*>(&(*body)[0]), body->size());
  wipe(encKey, sizeof encKey);
  std::memcpy(id, h.id, 16);
  return TemplateStatus::Ok;
}

// The file up to and including its MAC: header, wraps, encrypted body.
std::vector<uint8_t> assemble(const uint8_t id[16], uint8_t flags, const std::vector<Wrap>& wraps,
                              const uint8_t nonce[16], const std::string& body, const std::vector<Key>& shares) {
  std::vector<uint8_t> f(kMagic, kMagic + 8);
  f.push_back(kVersion);
  f.push_back(flags);
  append(f, id, 16);
  f.push_back(uint8_t(wraps.size()));
  for (const Wrap& w : wraps) {
    f.push_back(w.kind), f.push_back(w.group);
    put16(f, uint32_t(w.data.size()));
    append(f, w.data.data(), w.data.size());
  }
  append(f, nonce, 16);
  put32(f, uint32_t(body.size()));
  const size_t bodyAt = f.size();
  append(f, body.data(), body.size());
  uint8_t encKey[32], macKey[32], mac[32];
  contentKeys(shares, encKey, macKey);
  if (!body.empty()) vault::aes256Ctr(encKey, nonce, &f[bodyAt], body.size());
  vault::hmacSha256(macKey, 32, f.data(), f.size(), mac);
  append(f, mac, 32);
  wipe(encKey, sizeof encKey);
  wipe(macKey, sizeof macKey);
  return f;
}

// Writes an encrypted template (replacing `path` only once the new file is complete).
TemplateStatus writeFile(const std::string& dir, const std::string& path, const std::string& body,
                         const uint8_t id[16], const std::string& password, std::string* err) {
  if (!vault::available()) return status(err, TemplateStatus::Unsupported, "built without encryption support");
  if (body.size() > kMaxBody) return status(err, TemplateStatus::WriteFailed, "the template is too large");
  const size_t groups = password.empty() ? 1 : 2;
  std::vector<Key> shares(groups);
  uint8_t nonce[16], salt[16];
  auto wipeAll = [&] {
    for (Key& k : shares) wipe(k.data(), 32);
  };
  for (Key& k : shares)
    if (!vault::randomBytes(k.data(), 32)) return status(err, TemplateStatus::WriteFailed, "no random numbers");
  if (!vault::randomBytes(nonce, 16) || !vault::randomBytes(salt, 16)) {
    wipeAll();
    return status(err, TemplateStatus::WriteFailed, "no random numbers");
  }
  std::vector<Wrap> wraps(groups);
  if (!makeMachineWrap(dir, id, shares[0].data(), &wraps[0], err)) {
    wipeAll();
    return TemplateStatus::WriteFailed;
  }
  if (groups > 1) {
    const uint32_t iterations = vault::calibratedIterations();
    uint8_t kek[32], enc[32], tag[16];
    passwordKek(password, id, salt, iterations, kek);
    shareWrap(kek, shares[1].data(), enc, tag);
    wipe(kek, sizeof kek);
    Wrap& w = wraps[1];
    w.kind = kWrapPassword, w.group = 1;
    put32(w.data, iterations);
    append(w.data, salt, 16), append(w.data, enc, 32), append(w.data, tag, 16);
  }
  std::vector<uint8_t> f = assemble(id, 0, wraps, nonce, body, shares);
  const bool ok = fileio::writeReplacing(path, f);
  unlocked().dropId(id);
  if (ok && groups > 1) unlocked().put(cacheKey(id, salt), shares[1].data());
  wipeAll();
  return ok ? TemplateStatus::Ok : status(err, TemplateStatus::WriteFailed, "cannot write " + path);
}

bool newId(uint8_t id[16]) { return vault::randomBytes(id, 16); }

// A 0.5 template: plain key=value text that starts like one.
bool isPlainTemplate(const std::vector<uint8_t>& f) {
  static const char a[] = "# EasyPdf stamp template", b[] = "kind=stamp";
  auto starts = [&f](const char* s) { return f.size() >= std::strlen(s) && std::memcmp(f.data(), s, std::strlen(s)) == 0; };
  if (!starts(a) && !starts(b)) return false;
  return std::none_of(f.begin(), f.end(), [](uint8_t c) { return c < 0x20 && c != '\t' && c != '\n' && c != '\r'; });
}

TemplateStatus readTemplate(const std::string& path, std::vector<uint8_t>* f, std::string* err) {
  if (path.empty()) return status(err, TemplateStatus::NotFound, "invalid template name");
  if (!fileio::readAll(path, f)) return status(err, TemplateStatus::NotFound, "no such template");
  if (f->size() > kMaxFile) return status(err, TemplateStatus::Damaged, "the template file was changed or damaged");
  return TemplateStatus::Ok;
}

// Plain 0.5 template -> props, re-saved encrypted with a new id. The plain file is replaced only
// once the encrypted one is written; if that fails, the plain one stays and still works.
TemplateStatus migrate(const std::string& dir, const std::string& path, const std::vector<uint8_t>& f,
                       AnnotProps* out, uint8_t id[16], std::string* err) {
  AnnotProps p;
  if (f.size() > kMaxBody || !stampTemplateFromText(std::string(f.begin(), f.end()), &p))
    return status(err, TemplateStatus::Damaged, "the template file was changed or damaged");
  if (!newId(id)) return status(err, TemplateStatus::WriteFailed, "no random numbers");
  p.templateId = hex(id, 16);
  std::string note;
  if (writeFile(dir, path, stampTemplateText(p), id, std::string(), &note) != TemplateStatus::Ok && err)
    *err = "kept unencrypted: " + note;
  *out = std::move(p);
  return TemplateStatus::Ok;
}

TemplateStatus loadTemplate(const std::string& dir, const std::string& name, AnnotProps* out,
                            const std::string& password, bool useCache, std::string* body, uint8_t id[16],
                            std::string* err) {
  const std::string path = stampTemplatePath(dir, name);
  std::vector<uint8_t> f;
  TemplateStatus st = readTemplate(path, &f, err);
  if (st != TemplateStatus::Ok) return st;
  if (!isEncrypted(f)) {
    if (!isPlainTemplate(f)) return status(err, TemplateStatus::Damaged, "the template file was changed or damaged");
    if (!vault::available()) return status(err, TemplateStatus::Unsupported, "built without encryption support");
    AnnotProps p;
    uint8_t nid[16];
    st = migrate(dir, path, f, &p, nid, err);
    if (st != TemplateStatus::Ok) return st;
    if (body) {  // the new file's text and id
      *body = stampTemplateText(p);
      std::memcpy(id, nid, 16);
    }
    if (out) *out = std::move(p);
    return st;
  }
  if (f.size() > 9 && (f[9] & kFlagSeal))
    return status(err, TemplateStatus::ProtectedSeal, "a protected seal: it needs an authorised key and a code");
  std::string text;
  uint8_t fid[16];
  st = openFile(dir, f, password, useCache, &text, fid, err);
  if (st != TemplateStatus::Ok) return st;
  AnnotProps p;
  const bool ok = stampTemplateFromText(text, &p) && p.templateId == hex(fid, 16);
  if (ok && body) {
    *body = text;
    std::memcpy(id, fid, 16);
  }
  wipe(&text[0], text.size());
  if (!ok) return status(err, TemplateStatus::Damaged, "the template file was changed or damaged");
  if (out) *out = std::move(p);
  return TemplateStatus::Ok;
}
}  // namespace

const char* templateStatusText(TemplateStatus s) {
  switch (s) {
    case TemplateStatus::Ok: return "ok";
    case TemplateStatus::NotFound: return "no such template";
    case TemplateStatus::NeedsPassword: return "the template needs its password";
    case TemplateStatus::WrongPassword: return "wrong password";
    case TemplateStatus::WrongMachine: return "the template was made on another computer or by another user account";
    case TemplateStatus::Damaged: return "the template file was changed or damaged";
    case TemplateStatus::Unsupported: return "the template was made by a newer version, or encryption is not available";
    case TemplateStatus::WriteFailed: return "cannot write the template";
    case TemplateStatus::ProtectedSeal: return "a protected seal: it needs an authorised key and a code";
  }
  return "";
}

bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p, std::string* error) {
  return saveStampTemplate(dir, name, p, std::string(), error);
}

bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p0,
                       const std::string& password, std::string* error) {
  const std::string path = stampTemplatePath(dir, name);
  if (path.empty()) return fail(error, "invalid template name");
  uint8_t id[16];
  if (!newId(id)) return fail(error, "no random numbers");
  AnnotProps p = p0;
  p.templateId = hex(id, 16);
  std::string body = stampTemplateText(p);
  const bool ok = writeFile(dir, path, body, id, password, error) == TemplateStatus::Ok;
  wipe(&body[0], body.size());
  return ok;
}

TemplateStatus loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out,
                                 const std::string& password, std::string* error) {
  return loadTemplate(dir, name, out, password, true, nullptr, nullptr, error);
}

bool loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out) {
  return loadStampTemplate(dir, name, out, std::string()) == TemplateStatus::Ok;
}

StampTemplateInfo stampTemplateInfo(const std::string& dir, const std::string& name) {
  StampTemplateInfo info;
  std::vector<uint8_t> f;
  if (readTemplate(stampTemplatePath(dir, name), &f, nullptr) != TemplateStatus::Ok) return info;
  info.exists = true;
  if (!isEncrypted(f)) {
    info.plain = isPlainTemplate(f);
    return info;
  }
  Header h;
  if (parse(f, &h) != TemplateStatus::Ok) return info;
  info.id = hex(h.id, 16);
  info.protectedSeal = (h.flags & kFlagSeal) != 0;
  for (const Wrap& w : h.wraps)
    if (w.kind == kWrapPassword && w.data.size() == 68) {
      info.hasPassword = true;
      info.unlocked = info.unlocked || unlocked().has(cacheKey(h.id, w.data.data() + 4));
    }
  return info;
}

TemplateStatus changeStampTemplatePassword(const std::string& dir, const std::string& name,
                                           const std::string& oldPassword, const std::string& newPassword,
                                           std::string* error) {
  std::string body;
  uint8_t id[16] = {0};
  // The old password itself, not this session's unlock: someone at an unlocked computer cannot
  // take the password off.
  TemplateStatus st = loadTemplate(dir, name, nullptr, oldPassword, false, &body, id, error);
  if (st != TemplateStatus::Ok) return st;
  st = writeFile(dir, stampTemplatePath(dir, name), body, id, newPassword, error);
  wipe(&body[0], body.size());
  return st;
}

void lockStampTemplates() { unlocked().clear(); }
int unlockedStampTemplateCount() { return unlocked().size(); }

// ------------------------------------------------------------------ protected seal files
bool vault::buildSealFile(const uint8_t id[16], const uint8_t share[32], const std::vector<SealWrap>& wraps,
                          const std::string& body, const std::string& info, const std::vector<uint8_t>& adminDer,
                          std::vector<uint8_t>* out) {
  if (!available() || wraps.empty() || int(wraps.size()) > kMaxWraps || body.size() > kMaxBody ||
      info.size() > kMaxTrailerPart || adminDer.empty() || adminDer.size() > kMaxTrailerPart)
    return false;
  std::vector<Wrap> ws;
  for (const SealWrap& s : wraps) {
    if (s.enc.empty() || s.enc.size() > 4096) return false;
    Wrap w;
    w.kind = kWrapCertificate, w.group = 0;
    append(w.data, s.thumb, 32), append(w.data, s.enc.data(), s.enc.size());
    ws.push_back(std::move(w));
  }
  uint8_t nonce[16];
  if (!randomBytes(nonce, sizeof nonce)) return false;
  std::vector<Key> shares(1);
  std::memcpy(shares[0].data(), share, 32);
  *out = assemble(id, kFlagSeal, ws, nonce, body, shares);
  wipe(shares[0].data(), 32);
  put32(*out, uint32_t(info.size()));
  append(*out, info.data(), info.size());
  put32(*out, uint32_t(adminDer.size()));
  append(*out, adminDer.data(), adminDer.size());
  return true;
}

void vault::appendSealCms(std::vector<uint8_t>* f, const std::vector<uint8_t>& cms) {
  put32(*f, uint32_t(cms.size()));
  append(*f, cms.data(), cms.size());
}

TemplateStatus vault::parseSealFile(const std::vector<uint8_t>& f, SealFile* out) {
  Header h;
  if (f.size() > kMaxFile) return TemplateStatus::Damaged;
  TemplateStatus st = parse(f, &h);
  if (st != TemplateStatus::Ok) return st;
  if (!(h.flags & kFlagSeal)) return TemplateStatus::NotFound;  // a template, not a seal
  std::memcpy(out->id, h.id, 16);
  out->wraps.clear();
  for (const Wrap& w : h.wraps) {
    SealWrap s;
    std::memcpy(s.thumb, w.data.data(), 32);
    s.enc.assign(w.data.begin() + 32, w.data.end());
    out->wraps.push_back(std::move(s));
  }
  // u32 + part, three times; each bounded by what is left
  size_t p = h.trailerAt;
  auto part = [&](std::vector<uint8_t>* v) {
    if (f.size() - p < 4) return false;
    const size_t n = get32(&f[p]);
    p += 4;
    if (n > kMaxTrailerPart || f.size() - p < n) return false;
    v->assign(f.begin() + long(p), f.begin() + long(p + n));
    p += n;
    return true;
  };
  std::vector<uint8_t> info;
  if (!part(&info) || !part(&out->adminDer)) return TemplateStatus::Damaged;
  out->signedLen = p;
  if (!part(&out->cms) || p != f.size()) return TemplateStatus::Damaged;
  out->info.assign(info.begin(), info.end());
  return TemplateStatus::Ok;
}

bool vault::openSealBody(const std::vector<uint8_t>& f, const uint8_t share[32], std::string* body) {
  Header h;
  if (parse(f, &h) != TemplateStatus::Ok || !(h.flags & kFlagSeal)) return false;
  std::vector<Key> shares(1);
  std::memcpy(shares[0].data(), share, 32);
  uint8_t encKey[32], macKey[32], mac[32];
  contentKeys(shares, encKey, macKey);
  wipe(shares[0].data(), 32);
  hmacSha256(macKey, 32, f.data(), h.macAt, mac);
  const bool good = equalConstTime(mac, &f[h.macAt], 32);
  wipe(macKey, sizeof macKey);
  if (good) {
    body->assign(f.begin() + long(h.bodyAt), f.begin() + long(h.macAt));
    if (!body->empty()) aes256Ctr(encKey, &f[h.nonceAt], reinterpret_cast<uint8_t*>(&(*body)[0]), body->size());
  }
  wipe(encKey, sizeof encKey);
  return good;
}

bool vault::sealLogKey(const std::string& dir, uint8_t key[32]) {
  if (!available()) return false;
#ifdef _WIN32
  // A random key kept in <dir>/.logkey, protected by DPAPI for this user.
  static const uint8_t kId[16] = {'s', 'e', 'a', 'l', '-', 'l', 'o', 'g', 0, 0, 0, 0, 0, 0, 0, 1};
  const std::string path = dir + "/.logkey";
  std::vector<uint8_t> w, k;
  if (fileio::readAll(path, &w)) {
    if (!dpapi(false, kId, w, &k) || k.size() != 32) return wipe(k.data(), k.size()), false;
  } else {
    k.resize(32);
    if (!randomBytes(k.data(), 32) || !dpapi(true, kId, k, &w) || !fileio::writeReplacing(path, w))
      return wipe(k.data(), k.size()), false;
  }
  std::memcpy(key, k.data(), 32);
  wipe(k.data(), k.size());
  return true;
#else
  uint8_t secret[32], kid[8];
  if (!machineSecret(dir, true, secret, kid, nullptr)) return false;
  hmacSha256(secret, 32, "seal-log", 8, key);
  wipe(secret, sizeof secret);
  return true;
#endif
}

}  // namespace easypdf
