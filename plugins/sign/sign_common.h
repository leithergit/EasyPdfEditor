/* EasyPdf Editor "sign" plugin: helpers shared by the backends (plain C).
 * A tiny growable buffer, a DER writer for the few CMS structures the
 * plugin builds itself, and string helpers for EpCert / EpVerifyInfo. */
#ifndef EP_SIGN_COMMON_H
#define EP_SIGN_COMMON_H

#include <stddef.h>
#include <stdint.h>

#include "../../src/plugin/easypdf_plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Buf {
  unsigned char* p;
  size_t n, cap;
  int oom; /* set when an allocation failed; every later write is a no-op */
} Buf;

void buf_free(Buf* b);
void buf_add(Buf* b, const void* data, size_t len);
void buf_byte(Buf* b, unsigned char c);

/* DER: tag + definite length + content. */
void der_header(Buf* out, unsigned char tag, size_t len);
void der_tlv(Buf* out, unsigned char tag, const void* content, size_t len);
/* Appends tag+len+content of `in`, then frees `in`. */
void der_wrap(Buf* out, unsigned char tag, Buf* in);
/* OID given as DER content bytes (no tag/length). */
void der_oid(Buf* out, const char* oid, size_t len);
/* AlgorithmIdentifier { oid, NULL } or { oid } when withNull is 0. */
void der_alg(Buf* out, const char* oid, size_t len, int withNull);
/* DER SET OF: sorts the encoded elements as X.690 requires, wraps them in a SET (0x31),
 * frees the elements. */
void der_set_of(Buf* out, Buf* items, int count);

/* UTCTime (1950..2049) or GeneralizedTime for `t` (seconds since 1970, UTC). */
void der_time(Buf* out, int64_t t);
/* ESS signing-certificate-v2 attribute value (SigningCertificateV2 with one ESSCertIDv2,
 * SHA-256 hash of the certificate, the default algorithm, so it is left out). */
void der_signing_cert_v2(Buf* out, const unsigned char sha256[32]);

/* Well-known OIDs (DER content bytes). */
#define OID_DATA "\x2a\x86\x48\x86\xf7\x0d\x01\x07\x01"
#define OID_SIGNED_DATA "\x2a\x86\x48\x86\xf7\x0d\x01\x07\x02"
#define OID_SHA256 "\x60\x86\x48\x01\x65\x03\x04\x02\x01"
#define OID_RSA "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01"
#define OID_ECDSA_SHA256 "\x2a\x86\x48\xce\x3d\x04\x03\x02"
#define OID_CONTENT_TYPE "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x03"
#define OID_MESSAGE_DIGEST "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x04"
#define OID_SIGNING_TIME "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x05"
#define OID_SIGNING_CERT_V2 "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x10\x02\x2f"
#define OIDLEN(x) (sizeof(x) - 1)

/* Copies a UTF-8 message into err (always terminated). */
void set_err(char* err, int errLen, const char* msg);
/* strdup that returns "" on NULL input; free with free(). */
char* ep_strdup(const char* s);
/* "YYYY-MM-DDTHH:MM:SSZ" */
void iso_time(char* out, size_t n, int y, int mo, int d, int h, int mi, int s);
void free_cert_array(EpCert* certs, int count);
/* Appends "KEY=value" to a ", " separated distinguished-name string. */
void dn_append(Buf* out, const char* key, const char* value, size_t len);
/* Converts a BMPString (UTF-16BE) to UTF-8 into out. */
void bmp_to_utf8(Buf* out, const unsigned char* s, size_t len);

#ifdef __cplusplus
}
#endif
#endif
