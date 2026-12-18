// EasyPdf Editor - PDF digital signatures (read, verify, sign).
//
// Reading needs only qpdf. Signing and verifying need the optional "sign" plugin
// (plugins/sign: Windows CryptoAPI, or Mbed TLS on Linux/macOS), loaded on first use.
// A new signature is written as an incremental update appended to the original bytes, so
// signatures that are already in the file stay valid.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "easypdf/document.h"

namespace easypdf {

// True when the "sign" plugin is present (does not load it).
bool signPluginAvailable();

struct SigningCert {
  std::string id;        // pass as SignOptions::certId
  std::string subject;   // "CN=Alice 123, O=Example"
  std::string issuer;
  std::string notBefore, notAfter;  // ISO 8601 UTC
  bool hasPrivateKey = false;
  bool onHardware = false;          // smart card / token / HSM
};
// Certificates the plugin can sign with (Windows certificate store "MY", PKCS#11 tokens).
bool listSigningCerts(std::vector<SigningCert>* out, std::string* error = nullptr);
// Common name of a subject string ("CN=Alice 123, O=Example" -> "Alice 123"); the whole
// string when it has no CN.
std::string commonName(const std::string& subject);

struct SignOptions {
  std::string certId;               // from listSigningCerts, or empty to use pfxPath
  std::string pfxPath, password;    // .pfx/.p12 file and its password; with certId: token PIN (optional)
  std::string reason, location, contactInfo;
  std::string name;                 // /Name; empty = the certificate's common name
  std::string fieldName;            // empty = "Signature1", "Signature2", ...
  bool visible = false;
  int page = 0;                     // page of the visible signature (0-based)
  RectF rect;                       // page space
  std::string imagePath;            // optional picture (handwritten signature, seal), left part
  std::string fontFile;             // .ttf/.otf for non-Latin text in the appearance
  std::vector<std::string> appearanceLines;  // empty = name, date, reason, location with these labels:
  std::string dateLabel = "Date: ", reasonLabel = "Reason: ", locationLabel = "Location: ";
  size_t reserve = 0;               // bytes kept for the CMS; 0 = automatic
  // Seal (stamp and sign, 0.6): sealAnnot >= 0 turns that stamp annotation (its index in the
  // /Annots of `page`, a /Stamp with a normal appearance stream) into the visible signature:
  // the widget gets the stamp's /Rect and /AP /N (so it looks exactly the same, rotation
  // included) and takes the stamp's place in /Annots in the same update, so the seal is drawn
  // once. visible, rect, imagePath and appearanceLines are ignored then.
  int sealAnnot = -1;
  // Usage record, written (and signed) as /EasyPdfSeal in the signature dictionary; empty
  // values are left out. sealHost only when the user chose to record it.
  std::string sealTemplate, sealText, sealUser, sealHost;
  // 0.7 protected seal: its id, the subject of the authorized certificate that opened it (and
  // signs), and how the use was confirmed ("totp", "totp-recent", "recovery"). /Seal, /Authorized
  // and /Auth in /EasyPdfSeal.
  std::string sealId, sealAuthorized, sealAuth;
};
// Signs `in` (the bytes of a saved, unencrypted PDF) and appends the signature as an
// incremental update. *out = in + update.
bool signPdf(const std::vector<uint8_t>& in, const SignOptions& opt, std::vector<uint8_t>* out,
             std::string* error = nullptr);

enum class SignatureStatus {
  NotChecked,           // readSignatures only
  Valid,                // signature matches, signer trusted, no disallowed later changes
  Invalid,              // signature or byte range does not match the document
  UnknownSigner,        // signature matches, but the certificate is not from a trusted authority
  ModifiedAfterSigning, // signed revision intact, but later updates changed the document
  CannotCheck           // plugin missing, unsupported format (e.g. document timestamp)
};
const char* signatureStatusName(SignatureStatus s);  // "valid", "invalid", ...

// Every object that a later incremental update adds or changes is examined. Accepted
// ("Signatures"): the same catalog object and /Encrypt in the trailer (/Info and /ID may
// change, as tools update dates and the file identifier); new signature value dictionaries;
// new signature widgets/fields whose OWN /FT is /Sig (a widget kid only under a new top-level
// signature field), in the form's /Fields, without actions, holding a new signature value if
// they have an appearance, with their /AP streams and the new fonts, images and XObjects these
// use; an empty signature field of the signed revision gaining /V, /AP, /AS;
// the AcroForm gaining /Fields entries, /SigFlags, /DR entries or a /DA it lacked; page /Annots
// gaining such widgets; /DSS (and VRI) data, /Perms, /Extensions, /Metadata and /Info; cross-
// reference and object streams. Anything else, a removed object, or a reference in the signed
// revision to an object number only defined later, is "Other". New objects that nothing
// reachable from the trailer refers to (e.g. a replaced appearance left behind) are ignored.
enum class LaterChanges {
  None,        // the signature covers the whole file
  Signatures,  // later updates only add signatures (and their fields, appearances, DSS)
  Other        // anything else changed after signing
};

struct SignatureInfo {
  std::string fieldName;
  int page = -1;            // page of the widget, -1 if not on a page
  RectF rect;
  bool visible = false;     // non-empty widget rectangle
  std::string name, time;   // /Name, /M (as written, "D:2026...")
  std::string reason, location, contactInfo;
  std::string filter, subFilter, type;  // type: "Sig" or "DocTimeStamp"
  std::vector<long long> byteRange;
  bool byteRangeValid = false;   // [0 a b c], gap holds exactly /Contents, inside the file
  bool coversRevision = false;   // the signed bytes end at a revision end (%%EOF)
  bool coversWholeFile = false;
  long long signedLength = 0;    // b + c
  int revision = 0, revisions = 0;  // 1-based revision closed by this signature / total
  LaterChanges laterChanges = LaterChanges::None;
  std::string changes;           // what changed later, when laterChanges == Other
  std::vector<uint8_t> contents; // the CMS (DER), padding removed

  // Filled by verifySignatures.
  SignatureStatus status = SignatureStatus::NotChecked;
  bool signatureValid = false, certTrusted = false, certExpired = false;
  std::string signer, signingTime, message;

  // /EasyPdfSeal of a seal (stamp and sign); seal is false when the signature has none.
  bool seal = false;
  std::string sealTemplate, sealText, sealUser, sealHost;
  std::string sealId, sealAuthorized, sealAuth;  // 0.7 protected seals
};

// Lists the signature fields that hold a signature, in the order of the form's field tree.
std::vector<SignatureInfo> readSignatures(const std::vector<uint8_t>& pdf, std::string* error = nullptr);
// readSignatures + cryptographic check through the plugin; fills status and details.
// Returns false (error set) when the plugin is missing; sigs are still listed then.
bool verifySignatures(const std::vector<uint8_t>& pdf, std::vector<SignatureInfo>* sigs,
                      std::string* error = nullptr);

// ------------------------------------------------------------ 0.7 key functions (protected seals)
// Thin wrappers over the sign plugin's EpSignApi key functions (src/plugin/easypdf_plugin.h,
// ABI 2). Each returns false with *error set when the plugin is missing, is older (the function
// is NULL) or the call fails. Key: certId from listSigningCerts, or empty with pfxPath+password.
enum SealKeyFunction : unsigned {
  kSealCertDer = 1, kSealEncryptTo = 2, kSealDecrypt = 4, kSealVerifyWith = 8, kSealCreateKey = 16
};
// Bits of the functions the plugin has (loads it; 0 without the plugin).
unsigned sealKeyFunctions();
bool sealCertDer(const std::string& certId, const std::string& pfxPath, const std::string& password,
                 std::vector<uint8_t>* der, std::string* error = nullptr);
bool sealEncryptTo(const std::vector<uint8_t>& certDer, const std::vector<uint8_t>& in, std::vector<uint8_t>* out,
                   std::string* error = nullptr);
// The OS may ask for the key's PIN / Windows Hello here. *out is wiped by the caller.
bool sealDecrypt(const std::string& certId, const std::string& pfxPath, const std::string& password,
                 const std::vector<uint8_t>& in, std::vector<uint8_t>* out, std::string* error = nullptr);
// Detached CMS over `data` with the plugin's sign() (SHA-256).
bool sealSign(const std::string& certId, const std::string& pfxPath, const std::string& password,
              const std::vector<uint8_t>& data, std::vector<uint8_t>* cms, std::string* error = nullptr);
// True when `cms` is a valid signature over `data` by exactly the certificate `certDer`.
bool sealVerifyWith(const std::vector<uint8_t>& cms, const std::vector<uint8_t>& data,
                    const std::vector<uint8_t>& certDer, std::string* error = nullptr);
// New non-exportable key + self-signed certificate "CN=<commonName>" (where: 0 TPM if present,
// 1 TPM only, 2 software). *certId as listSigningCerts gives it.
bool sealCreateKey(const std::string& commonName, int where, std::string* certId, bool* onTpm,
                   std::string* error = nullptr);
// Tests only: use this EpSignApi instead of the plugin (nullptr: the plugin again).
void setSignApiForTests(const void* api);

}  // namespace easypdf
