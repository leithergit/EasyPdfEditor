// EasyPdf Editor - protected seals (use authorisation, 0.7).
//
// A protected seal is a stamp template that only the people it names can use, each use needing
//   1. the private key of one of the authorised certificates (TPM, smart card / USB key, .pfx):
//      the seal's content key is encrypted to each of them, so without a key the seal cannot even
//      be decrypted (the operating system asks for the key's PIN / Windows Hello);
//   2. a TOTP code (RFC 6238; 6 or 8 digits, 30 s, SHA-1, so Google / Microsoft Authenticator
//      and Authy work) from the custodian's phone, or one of 8 one-time recovery codes;
// and every use is stamped and signed with that same certificate and logged.
// The file is signed by its administrator; it is used only when the administrator's certificate
// is trusted on this computer (<dir>/admins/<SHA-256>.cer, added when the administrator creates
// a seal here or imports one with a fingerprint check).
//
// What the cryptography enforces and what is only checked by this program: see the top of
// src/core/sealauth.cpp. File format: src/core/stampvault.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "easypdf/annotprops.h"

namespace easypdf {

// ------------------------------------------------------------------ one-time codes
enum class OtpHash : uint8_t { Sha1, Sha256 };
// RFC 4226 HOTP / RFC 6238 TOTP (period 30 s). Codes are zero-padded decimal strings.
std::string hotpCode(const std::vector<uint8_t>& key, uint64_t counter, int digits, OtpHash h = OtpHash::Sha1);
std::string totpCode(const std::vector<uint8_t>& key, int64_t unixTime, int digits, OtpHash h = OtpHash::Sha1);
// RFC 4648 Base32 (no padding); decoding ignores case, spaces, '-' and '='.
std::string base32Encode(const std::vector<uint8_t>& data);
bool base32Decode(const std::string& text, std::vector<uint8_t>* out);
// otpauth://totp/EasyPdf%20Seal:<name>?secret=...&issuer=EasyPdf&digits=6&period=30
std::string otpauthUri(const std::string& sealName, const std::vector<uint8_t>& secret, int digits);

// ------------------------------------------------------------------ certificates
struct SealCert {
  std::vector<uint8_t> der;  // may be empty in SealInfo::authorized (only the thumbprint is kept)
  std::string subject;       // "CN=Alice, O=Example"
  std::string thumbprint;    // SHA-256 of the DER, 64 lower-case hex digits
};
std::string certThumbprint(const std::vector<uint8_t>& der);
// The subject of a DER certificate as "CN=..., O=..." (most specific first); "" if unreadable.
std::string certSubject(const std::vector<uint8_t>& der);
// "AB12 CD34 ..." (upper case, groups of 4) for showing a thumbprint to compare by phone.
std::string fingerprintText(const std::string& thumbprint);
// A certificate from a file: .cer/.crt/.der (DER or PEM) directly; .pfx/.p12 (with its
// password) through the sign plugin.
bool loadSealCert(const std::string& path, const std::string& password, SealCert* out, std::string* error = nullptr);
// The certificate of a key the sign plugin lists (certId), or of a .pfx (certId empty).
bool sealCertOfKey(const std::string& certId, const std::string& pfxPath, const std::string& password, SealCert* out,
                   std::string* error = nullptr);

// ------------------------------------------------------------------ status
enum class SealStatus : uint8_t {
  Ok,
  NotFound,        // no such file / not a protected seal
  Damaged,         // changed or broken file
  Unsupported,     // newer format, or no encryption in this build
  NoPlugin,        // the sign plugin (or its 0.7 key functions) is missing
  Unsigned,        // the file carries no administrator signature
  BadSignature,    // the administrator signature does not match the file
  AdminNotTrusted, // the administrator's certificate is not trusted on this computer
  NotYetValid,
  Expired,
  ClockBack,       // this computer's clock is more than 10 minutes behind the latest use seen
  LockedOut,       // too many wrong codes: wait until SealSession::lockedUntil()
  StateDamaged,    // the local use record was changed
  NotAuthorized,   // the key's certificate is not one of the seal's
  KeyFailed,       // the key could not decrypt (wrong PIN, cancelled, card removed)
  WrongCode,
  CodeUsed,        // this code (or an older one) was already accepted
  WriteFailed,
};
const char* sealStatusText(SealStatus s);  // short English message (CLI, logs)

// ------------------------------------------------------------------ creating
struct SealSecrets {  // shown once at creation, then only the hashes of the recovery codes are kept
  std::vector<uint8_t> totp;          // 20 random bytes
  std::vector<std::string> recovery;  // 8 codes "XXXXX-XXXXX"
  ~SealSecrets();
};
bool newSealSecrets(SealSecrets* out);

struct NewSeal {
  std::string name;               // also the template name
  AnnotProps look;                // the stamp's look
  int64_t notBefore = 0;          // Unix seconds; 0: from now
  int64_t notAfter = 0;           // 0: permanent
  int digits = 6;                 // 6 or 8
  int everyMinutes = 0;           // 0: a code at every use; N: once within N minutes on a computer
  std::vector<SealCert> authorized;                  // with DER, 1..16
  std::string adminCertId, adminPfx, adminPassword;  // the administrator's key: signs the file
};
// Checks a code during set-up (the phone was scanned): *step = its time step.
bool checkSetupCode(const SealSecrets& s, int digits, const std::string& code, int64_t now, int64_t* step);
// Encrypts to the authorised certificates, signs with the administrator's key (the OS may ask for
// its PIN), writes <dir>/<name>.stamp, trusts the administrator here, and records `usedStep`
// (the set-up code) as used. *id: the seal id (32 hex digits).
SealStatus createProtectedSeal(const std::string& dir, const NewSeal& s, const SealSecrets& secrets,
                               int64_t usedStep, int64_t now, std::string* id, std::string* error = nullptr);

// ------------------------------------------------------------------ reading
struct SealInfo {
  std::string id, name;
  int64_t notBefore = 0, notAfter = 0;  // notAfter 0: permanent
  int digits = 6, everyMinutes = 0;
  std::vector<SealCert> authorized;     // subject + thumbprint
  SealCert admin;                       // with DER
  bool adminTrusted = false;            // pinned in <adminsDir>
  bool signatureValid = false;          // checked with the plugin (readSealInfo verify = true)
};
// The clear part of a seal file (no key needed). verify: also check the administrator signature
// (needs the plugin); without verify, the result is for display only.
SealStatus readSealInfo(const std::string& file, const std::string& adminsDir, bool verify, SealInfo* out,
                        std::string* error = nullptr);
// <dir>/admins
std::string sealAdminsDir(const std::string& dir);
// <dir>/<name>.stamp, the seal's file as the template list names it
std::string sealFile(const std::string& dir, const std::string& name);
// The name of the protected seal in `dir` with this id; "" if none.
std::string sealNameOfId(const std::string& dir, const std::string& id);
// Trusts an administrator certificate on this computer (after the user compared its fingerprint).
bool trustSealAdmin(const std::string& dir, const SealCert& admin, std::string* error = nullptr);

// ------------------------------------------------------------------ using
class SealSession;
// Checks the administrator signature and trust, the validity (against the later of `now` and the
// latest use seen here), the clock and the lock-out, then decrypts with the key (certId, or a
// .pfx with its password; the OS may ask for the PIN). Every use decrypts again: nothing is
// remembered between uses.
SealStatus openProtectedSeal(const std::string& dir, const std::string& name, const std::string& certId,
                             const std::string& pfxPath, const std::string& password, int64_t now, SealSession* out,
                             std::string* error = nullptr);
// Accepts a TOTP code (±1 step, newer than any accepted before) or an unused recovery code; empty
// `code` only when !needsCode(). 5 wrong codes lock the seal for 5 minutes. *auth: "totp",
// "totp-recent" (within everyMinutes) or "recovery".
SealStatus confirmSealUse(const std::string& dir, SealSession& s, const std::string& code, int64_t now,
                          std::string* auth, std::string* error = nullptr);
// An opened protected seal. Its secrets stay in memory only while it lives (wiped after).
class SealSession {
 public:
  SealSession() = default;
  SealSession(const SealSession&) = delete;
  SealSession& operator=(const SealSession&) = delete;
  ~SealSession();
  const SealInfo& info() const { return info_; }
  const AnnotProps& look() const { return look_; }    // templateId = the seal id
  const std::string& authorized() const { return authorized_; }  // subject of the key used
  bool needsCode() const { return needsCode_; }       // false within everyMinutes of the last code
  int64_t lockedUntil() const { return lockedUntil_; }  // also set when open/confirm say LockedOut
  bool confirmed() const { return confirmed_; }

 private:
  friend SealStatus openProtectedSeal(const std::string&, const std::string&, const std::string&, const std::string&,
                                      const std::string&, int64_t, SealSession*, std::string*);
  friend SealStatus confirmSealUse(const std::string&, SealSession&, const std::string&, int64_t, std::string*,
                                   std::string*);
  SealInfo info_;
  AnnotProps look_;
  std::string authorized_, keyTag_;  // keyTag_: start of the key's certificate thumbprint
  std::string totp_, recoverySalt_;  // raw bytes
  std::vector<std::string> recoveryHashes_;
  bool needsCode_ = true, confirmed_ = false;
  int64_t lockedUntil_ = 0;
};
// The keys the sign plugin lists that may open this seal (certIds), for choosing one.
std::vector<std::string> authorizedKeys(const SealInfo& info, std::string* error = nullptr);

}  // namespace easypdf
