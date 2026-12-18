/* EasyPdf Editor plugin ABI (plain C, so a plugin can be built with any
 * compiler and never ties itself to the app's C++ runtime).
 *
 * A plugin is one shared library in <app>/plugins/<id>/ (or a folder listed in
 * EASYPDF_PLUGIN_PATH) named easypdf-<id>.dll / libeasypdf-<id>.so /
 * libeasypdf-<id>.dylib, with its data files (models, ...) beside it.
 * Nothing is installed: copying the folder in is the whole setup, deleting it
 * removes the plugin. The app never loads plugins at start-up; a plugin is
 * loaded the first time its feature is used (start-up speed, DEV_RULES).
 *
 * Every plugin exports exactly one function:
 *   EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host);
 * It returns a static descriptor or NULL. Memory a plugin hands out is
 * released with that plugin's own free functions.
 * Strings are UTF-8. File paths are UTF-8 on every platform. */
#ifndef EASYPDF_PLUGIN_H
#define EASYPDF_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#define EP_EXPORT __declspec(dllexport)
#else
#define EP_EXPORT __attribute__((visibility("default")))
#endif

#define EP_ABI_VERSION 2 /* 2: EpSignApi gained the key functions (0.7) */

enum EpKind { EP_KIND_OCR = 1, EP_KIND_SIGN = 2, EP_KIND_CONVERT = 3, EP_KIND_XFA = 4 };

/* Services the app gives the plugin. Any member may be NULL. */
typedef struct EpHost {
  int abi;                         /* EP_ABI_VERSION of the app */
  const char* appVersion;          /* "0.7.0" */
  const char* pluginDir;           /* folder of this plugin, UTF-8, no trailing slash */
  void (*log)(void* ctx, const char* msg);
  /* Progress for long work; returns 0 when the user cancelled. */
  int (*progress)(void* ctx, int done, int total);
  void* ctx;
} EpHost;

/* Buffer owned by the plugin; release with the api's freeBuffer. */
typedef struct EpBuffer {
  unsigned char* data;
  size_t size;
} EpBuffer;

typedef struct EpPlugin {
  int abi;               /* EP_ABI_VERSION the plugin was built for */
  int kind;              /* EpKind */
  const char* id;        /* "ocr", "sign", "office", "xfa" */
  const char* name;      /* human readable, English; the app translates known ids */
  const char* version;
  const char* licenses;  /* third-party licences, one line, e.g. "ncnn BSD-3; PP-OCR Apache-2.0" */
  const void* api;       /* EpOcrApi / EpSignApi / EpConvertApi / EpXfaApi, chosen by kind */
} EpPlugin;

typedef const EpPlugin* (*EpEntryFn)(const EpHost* host);
#define EP_ENTRY_NAME "easypdf_plugin_entry"

/* ------------------------------------------------------------------ OCR */
typedef struct EpOcrWord {
  float x0, y0, x1, y1;  /* box in image pixels, origin top-left */
  float confidence;      /* 0..1 */
  int line;              /* line number within the image, from 0, reading order */
  const char* text;      /* UTF-8, one word (or one CJK run) */
} EpOcrWord;

typedef struct EpOcrResult {
  int count;
  EpOcrWord* words;
} EpOcrResult;

typedef struct EpOcrApi {
  /* Comma separated language codes this install supports, e.g. "zh,en". */
  const char* (*languages)(void);
  /* lang: one or more codes from languages(), "+" separated. NULL on error. */
  void* (*open)(const char* lang, char* err, int errLen);
  /* 8-bit grey image, top-down rows. dpi helps scale-dependent models.
   * Returns 0 on success and sets *out (free with freeResult). */
  int (*recognize)(void* engine, const unsigned char* grey, int width, int height, int stride, int dpi,
                   EpOcrResult** out, char* err, int errLen);
  void (*freeResult)(EpOcrResult* r);
  void (*close)(void* engine);
} EpOcrApi;

/* --------------------------------------------------------------- signing */
typedef struct EpCert {
  const char* id;        /* opaque handle for sign(); stable while the plugin is loaded */
  const char* subject;   /* display form, e.g. "CN=Alice 123, O=Example" */
  const char* issuer;
  const char* notBefore; /* ISO 8601 UTC */
  const char* notAfter;
  int hasPrivateKey;
  int onHardware;        /* 1 when the key lives on a smart card / token / HSM */
} EpCert;

typedef struct EpVerifyInfo {
  int signatureValid;    /* CMS signature matches the data */
  int certTrusted;       /* chain builds to a trusted root (platform store) */
  int certExpired;
  char signer[256];      /* subject of the signing certificate */
  char signingTime[40];  /* ISO 8601 from the signed attributes, "" if none */
  char message[256];     /* reason when something is not valid */
} EpVerifyInfo;

typedef struct EpSignApi {
  /* Certificates with private keys the plugin can use (OS store, tokens).
   * *count set; free with freeCerts. Returns 0 on success. */
  int (*listCerts)(EpCert** certs, int* count, char* err, int errLen);
  void (*freeCerts)(EpCert* certs, int count);
  /* Detached CMS (PKCS#7) SignedData, SHA-256, over `data` (the PDF ByteRange
   * bytes). certId from listCerts, or NULL with pfxPath+password for a
   * .pfx/.p12 file. Returns 0 and fills *cms (free with freeBuffer). */
  int (*sign)(const char* certId, const char* pfxPath, const char* password, const unsigned char* data,
              size_t size, EpBuffer* cms, char* err, int errLen);
  /* Verifies a detached CMS over data. Returns 0 when it could be checked
   * (see info for the verdict), non-zero when the CMS could not be parsed. */
  int (*verify)(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                EpVerifyInfo* info);
  void (*freeBuffer)(EpBuffer* b);

  /* ---- 0.7: keys for protected seals (use authorization). Any may be NULL
   * when the platform can't do it; the app then hides that choice. ---- */
  /* DER of the certificate (certId from listCerts, or pfxPath+password). */
  int (*certDer)(const char* certId, const char* pfxPath, const char* password, EpBuffer* der,
                 char* err, int errLen);
  /* Encrypt a small secret (<= 190 bytes, e.g. a 32-byte key) to the public key
   * of a DER certificate: RSA-OAEP with SHA-256. No private key needed. */
  int (*encryptTo)(const unsigned char* certDer, size_t derSize, const unsigned char* in, size_t inSize,
                   EpBuffer* out, char* err, int errLen);
  /* Decrypt what encryptTo made, with the private key of certId (OS store,
   * TPM, smart card: the OS asks for the PIN / Windows Hello) or of a .pfx. */
  int (*decrypt)(const char* certId, const char* pfxPath, const char* password, const unsigned char* in,
                 size_t inSize, EpBuffer* out, char* err, int errLen);
  /* Verify a detached CMS over data against exactly this signer certificate
   * (DER), not the platform trust store. Fills info like verify. Only detached
   * SHA-256/384/512 signatures pass (no SHA-1, no embedded content). */
  int (*verifyWith)(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                    const unsigned char* certDer, size_t derSize, EpVerifyInfo* info);
  /* Create a new non-exportable RSA-2048 key with a self-signed certificate
   * "CN=<commonName>" in the current user's store. where: 0 = TPM when present,
   * else software; 1 = TPM only; 2 = software only. Writes the new certId
   * (as listCerts would return it) and *onTpm. Windows only for now. */
  int (*createKey)(const char* commonName, int where, char* certIdOut, int certIdLen, int* onTpm,
                   char* err, int errLen);
} EpSignApi;

/* ------------------------------------------------------------ conversion */
typedef struct EpConvertApi {
  /* Comma separated "from>to" pairs this install can do right now,
   * e.g. "docx>pdf,xlsx>pdf,pdf>docx". May depend on what is on the machine. */
  const char* (*formats)(void);
  /* Converts inPath to outPath. Returns 0 on success. */
  int (*convert)(const char* inPath, const char* outPath, const char* from, const char* to,
                 const EpHost* host, char* err, int errLen);
} EpConvertApi;


/* ------------------------------------------------------------------- XFA */
/* Appended for the "xfa" plugin (an XFA-capable PDFium, run in a helper process so V8 never
 * loads into the app). */
typedef struct EpXfaApi {
  /* Lays out the XFA form in inPath with its current data and writes a static PDF to
   * outPath: one page image per XFA page at dpi (72..600). password may be "" .
   * host->progress(ctx, done, total) is called per page. Returns 0 on success. */
  int (*flatten)(const char* inPath, const char* password, const char* outPath, int dpi,
                 const EpHost* host, char* err, int errLen);
  /* Pages of the XFA layout, or -1 with err set. */
  int (*pageCount)(const char* inPath, const char* password, char* err, int errLen);
} EpXfaApi;

#ifdef __cplusplus
}
#endif
#endif /* EASYPDF_PLUGIN_H */
