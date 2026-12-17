/* Internal interfaces of the Mbed TLS backend of the sign plugin. */
#ifndef EP_SIGN_MBED_H
#define EP_SIGN_MBED_H

#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>

#include "sign_common.h"

int ep_rng(void* ctx, unsigned char* out, size_t len);
/* "CN=..., O=..., C=..." (most specific first), NUL terminated. */
void ep_dn_string(const mbedtls_x509_name* name, Buf* out);
/* Detached CMS SignedData over data; chain = signer first. signHash signs a SHA-256 hash
 * (PKCS#1 v1.5 for RSA, DER ECDSA-Sig-Value for EC). */
int ep_cms_build(const mbedtls_x509_crt* chain, const unsigned char* data, size_t size, int isEc,
                 int (*signHash)(void* ctx, const unsigned char hash[32], Buf* sig, char* err, int errLen),
                 void* ctx, Buf* out, char* err, int errLen);
int ep_pfx_load(const unsigned char* der, size_t derLen, const char* password, mbedtls_pk_context* key,
                mbedtls_x509_crt* chain, int (*rng)(void*, unsigned char*, size_t), void* rngCtx, char* err,
                int errLen);

/* PKCS#11 tokens (pkcs11.c). */
void ep_p11_set_host(const EpHost* host);
int ep_p11_list(EpCert** certs, int* count, char* err, int errLen);
int ep_p11_sign(const char* certId, const char* pin, const unsigned char* data, size_t size, EpBuffer* cms,
                char* err, int errLen);

#endif
