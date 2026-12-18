// Small crypto helpers behind the encrypted stamp templates (stampvault.cpp). Internal: the
// core and its tests use them, the API is in easypdf/annotprops.h. SHA-256 and AES-256 come from
// qpdf's crypto provider (already linked: gnutls on Linux, qpdf's own code on Windows); HMAC,
// PBKDF2 and CTR mode are built on them here.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "easypdf/annotprops.h"

namespace easypdf {
namespace vault {

bool available();  // false when the core was built without qpdf
void sha256(const void* data, size_t n, uint8_t out[32]);
void hmacSha256(const void* key, size_t keyLen, const void* msg, size_t msgLen, uint8_t out[32]);
void pbkdf2Sha256(const void* password, size_t passwordLen, const void* salt, size_t saltLen,
                  uint32_t iterations, uint8_t* out, size_t outLen);
void aes256Block(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]);  // one block (ECB)
// AES-256-CTR in place; `iv` is the first counter block (big-endian increment).
void aes256Ctr(const uint8_t key[32], const uint8_t iv[16], uint8_t* data, size_t n);
bool randomBytes(void* out, size_t n);  // from the operating system
bool equalConstTime(const void* a, const void* b, size_t n);
void wipe(void* p, size_t n);  // not optimised away

// PBKDF2 iterations for a new password: measured once per process so that deriving the key
// costs about 200 ms here (at least 100 000).
uint32_t calibratedIterations();

// The key that signs the seal usage log kept in `dir` (this computer and account only; made on
// first use). False when there is none (no qpdf, no key file can be made).
bool sealLogKey(const std::string& dir, uint8_t key[32]);

// Protected seal files (0.7; format in stampvault.cpp, logic in sealauth.cpp).
struct SealWrap {
  uint8_t thumb[32];         // SHA-256 of the authorised certificate (DER)
  std::vector<uint8_t> enc;  // the group share, encrypted to it (EpSignApi::encryptTo)
};
struct SealFile {
  uint8_t id[16];
  std::vector<SealWrap> wraps;
  std::string info;                    // clear key=value text
  std::vector<uint8_t> adminDer, cms;  // admin certificate; its signature (empty: unsigned)
  size_t signedLen = 0;                // the CMS covers bytes [0, signedLen)
};
// Everything but the signature: append it with appendSealCms (an empty CMS: unsigned).
bool buildSealFile(const uint8_t id[16], const uint8_t share[32], const std::vector<SealWrap>& wraps,
                   const std::string& body, const std::string& info, const std::vector<uint8_t>& adminDer,
                   std::vector<uint8_t>* out);
void appendSealCms(std::vector<uint8_t>* f, const std::vector<uint8_t>& cms);
// Ok, NotFound (a template, not a seal), Damaged or Unsupported.
TemplateStatus parseSealFile(const std::vector<uint8_t>& f, SealFile* out);
// Checks the MAC with the share and decrypts the body; false: wrong share or changed file.
bool openSealBody(const std::vector<uint8_t>& f, const uint8_t share[32], std::string* body);

// Tests only. `machineSalt` is mixed into the machine binding (another value acts like another
// computer or account); `iterations` (0: calibrated) fixes the cost of new passwords.
void setTestHooks(const std::string& machineSalt, uint32_t iterations);

}  // namespace vault
}  // namespace easypdf
