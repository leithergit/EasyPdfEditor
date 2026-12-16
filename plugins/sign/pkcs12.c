/* .pfx / .p12 reader for the Mbed TLS backend (Mbed TLS has no PKCS#12 parser).
 *
 * Supports what real files use: PBES2 (PBKDF2 + AES/3DES-CBC, OpenSSL 3 and new
 * Windows exports), pbeWithSHAAnd3-KeyTripleDES-CBC / 2-Key 3DES, pbeWithSHAAnd40BitRC2
 * and 128BitRC2 (OpenSSL 1.x and older Windows exports), HMAC-SHA-1/2 integrity with the
 * PKCS#12 key derivation, plain and shrouded key bags, nested SafeContents.
 * Not supported (clear error): public-key privacy mode, PBMAC1, BER indefinite lengths. */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include <mbedtls/asn1.h>
#include <mbedtls/cipher.h>
#include <mbedtls/md.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/x509_crt.h>
#include <stdlib.h>
#include <string.h>

#include "sign_common.h"

size_t ep_rc2_cbc_decrypt(const unsigned char* key, size_t keyLen, int effectiveBits, const unsigned char iv[8],
                          unsigned char* data, size_t len);

#define OID_P12_KEYBAG "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x0a\x01\x01"
#define OID_P12_SHROUDED "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x0a\x01\x02"
#define OID_P12_CERTBAG "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x0a\x01\x03"
#define OID_P12_SAFECONTENTS "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x0a\x01\x06"
#define OID_X509_CERT "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x16\x01"
#define OID_ENCRYPTED_DATA "\x2a\x86\x48\x86\xf7\x0d\x01\x07\x06"
#define OID_PBES2 "\x2a\x86\x48\x86\xf7\x0d\x01\x05\x0d"
#define OID_PBE_3DES "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x01\x03"
#define OID_PBE_2DES "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x01\x04"
#define OID_PBE_RC2_128 "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x01\x05"
#define OID_PBE_RC2_40 "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x01\x06"

#define IS_OID(buf, oid) ((buf)->len == OIDLEN(oid) && memcmp((buf)->p, oid, OIDLEN(oid)) == 0)

typedef struct Pfx {
  const unsigned char* utf8;  /* password for PBES2 */
  size_t utf8Len;
  unsigned char* bmp;         /* password for PKCS#12 PBE / MAC: UTF-16BE + 00 00 */
  size_t bmpLen;
  mbedtls_pk_context* key;
  int haveKey;
  mbedtls_x509_crt* certs;
  int (*rng)(void*, unsigned char*, size_t);
  void* rngCtx;
  const char* error;          /* static message */
  int wrongPassword;
} Pfx;

/* UTF-8 -> UTF-16BE with a terminating 00 00 (RFC 7292 B.1). Empty password -> "00 00". */
static unsigned char* to_bmp(const char* s, size_t* outLen) {
  size_t n = strlen(s);
  unsigned char* o = (unsigned char*)malloc(n * 4 + 2);
  size_t k = 0;
  if (!o) return NULL;
  for (size_t i = 0; i < n;) {
    unsigned c = (unsigned char)s[i];
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (extra) c &= 0x3F >> extra;
    ++i;
    for (int e = 0; e < extra && i < n; ++e, ++i) c = (c << 6) | ((unsigned char)s[i] & 0x3F);
    if (c >= 0x10000) {
      c -= 0x10000;
      unsigned hi = 0xD800 + (c >> 10), lo = 0xDC00 + (c & 0x3FF);
      o[k++] = (unsigned char)(hi >> 8);
      o[k++] = (unsigned char)hi;
      o[k++] = (unsigned char)(lo >> 8);
      o[k++] = (unsigned char)lo;
    } else {
      o[k++] = (unsigned char)(c >> 8);
      o[k++] = (unsigned char)c;
    }
  }
  o[k++] = 0;
  o[k++] = 0;
  *outLen = k;
  return o;
}

/* PKCS#12 key derivation (RFC 7292 appendix B.2), any password length. */
static int p12_kdf(mbedtls_md_type_t mdType, const unsigned char* pwd, size_t pwdLen, const unsigned char* salt,
                   size_t saltLen, int iterations, int id, unsigned char* out, size_t outLen) {
  const mbedtls_md_info_t* md = mbedtls_md_info_from_type(mdType);
  if (!md || iterations < 1 || iterations > 10000000) return -1;
  size_t u = mbedtls_md_get_size(md);
  size_t v = (mdType == MBEDTLS_MD_SHA384 || mdType == MBEDTLS_MD_SHA512) ? 128 : 64;
  size_t sLen = saltLen ? v * ((saltLen + v - 1) / v) : 0;
  size_t pLen = pwdLen ? v * ((pwdLen + v - 1) / v) : 0;
  size_t iLen = sLen + pLen;
  unsigned char* I = (unsigned char*)malloc(iLen ? iLen : 1);
  unsigned char D[128], A[64], B[128];
  int ret = -1;
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  if (!I || mbedtls_md_setup(&ctx, md, 0) != 0) goto done;
  for (size_t i = 0; i < sLen; ++i) I[i] = salt[i % saltLen];
  for (size_t i = 0; i < pLen; ++i) I[sLen + i] = pwd[i % pwdLen];
  memset(D, id, v);
  for (size_t done = 0; done < outLen;) {
    if (mbedtls_md_starts(&ctx) || mbedtls_md_update(&ctx, D, v) || mbedtls_md_update(&ctx, I, iLen) ||
        mbedtls_md_finish(&ctx, A))
      goto done;
    for (int r = 1; r < iterations; ++r)
      if (mbedtls_md(md, A, u, A)) goto done;
    size_t take = outLen - done < u ? outLen - done : u;
    memcpy(out + done, A, take);
    done += take;
    if (done >= outLen) break;
    for (size_t i = 0; i < v; ++i) B[i] = A[i % u];
    for (size_t blk = 0; blk < iLen; blk += v) {  /* I_j = (I_j + B + 1) mod 2^(8v) */
      unsigned carry = 1;
      for (size_t i = v; i-- > 0;) {
        carry += (unsigned)I[blk + i] + B[i];
        I[blk + i] = (unsigned char)carry;
        carry >>= 8;
      }
    }
  }
  ret = 0;
done:
  mbedtls_md_free(&ctx);
  free(I);
  return ret;
}

/* Decrypts `data` (algorithm `alg`), returns malloc'ed plaintext or NULL. */
static unsigned char* decrypt(Pfx* x, const mbedtls_asn1_buf* algOid, const mbedtls_asn1_buf* params,
                              const unsigned char* data, size_t len, size_t* outLen) {
  unsigned char* out = (unsigned char*)malloc(len + 16);
  if (!out) return NULL;
  if (IS_OID(algOid, OID_PBES2)) {
    int r = mbedtls_pkcs5_pbes2_ext(params, MBEDTLS_PKCS5_DECRYPT, x->utf8, x->utf8Len, data, len, out, len + 16,
                                    outLen);
    if (r == 0) return out;
    if (r == MBEDTLS_ERR_PKCS5_PASSWORD_MISMATCH) {
      x->wrongPassword = 1;
      x->error = "wrong password";
    } else {
      x->error = "unsupported or damaged encryption in the .pfx file";
    }
    free(out);
    return NULL;
  }
  int keyLen = 0, rc2Bits = 0;
  mbedtls_cipher_type_t cipher = MBEDTLS_CIPHER_NONE;
  if (IS_OID(algOid, OID_PBE_3DES)) {
    keyLen = 24;
    cipher = MBEDTLS_CIPHER_DES_EDE3_CBC;
  } else if (IS_OID(algOid, OID_PBE_2DES)) {
    keyLen = 16;
    cipher = MBEDTLS_CIPHER_DES_EDE_CBC;
  } else if (IS_OID(algOid, OID_PBE_RC2_40)) {
    keyLen = 5;
    rc2Bits = 40;
  } else if (IS_OID(algOid, OID_PBE_RC2_128)) {
    keyLen = 16;
    rc2Bits = 128;
  } else {
    x->error = "the .pfx file uses an encryption algorithm this plugin does not support";
    free(out);
    return NULL;
  }
  /* pkcs-12PbeParams ::= SEQUENCE { salt OCTET STRING, iterations INTEGER } */
  unsigned char* p = params->p;
  const unsigned char* end = p + params->len;
  size_t saltLen;
  int iter = 0;
  if (params->tag != (MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
      mbedtls_asn1_get_tag(&p, end, &saltLen, MBEDTLS_ASN1_OCTET_STRING) != 0) {
    x->error = "damaged .pfx file";
    free(out);
    return NULL;
  }
  const unsigned char* salt = p;
  p += saltLen;
  if (mbedtls_asn1_get_int(&p, end, &iter) != 0) iter = 1;
  unsigned char key[24], iv[8];
  if (p12_kdf(MBEDTLS_MD_SHA1, x->bmp, x->bmpLen, salt, saltLen, iter, 1, key, (size_t)keyLen) ||
      p12_kdf(MBEDTLS_MD_SHA1, x->bmp, x->bmpLen, salt, saltLen, iter, 2, iv, 8)) {
    x->error = "damaged .pfx file";
    free(out);
    return NULL;
  }
  if (rc2Bits) {
    memcpy(out, data, len);
    size_t n = ep_rc2_cbc_decrypt(key, (size_t)keyLen, rc2Bits, iv, out, len);
    if (n == (size_t)-1) goto bad;
    *outLen = n;
    return out;
  }
  {
    mbedtls_cipher_context_t c;
    mbedtls_cipher_init(&c);
    size_t n1 = 0, n2 = 0;
    int r = mbedtls_cipher_setup(&c, mbedtls_cipher_info_from_type(cipher));
    if (!r) r = mbedtls_cipher_setkey(&c, key, keyLen * 8, MBEDTLS_DECRYPT);
    if (!r) r = mbedtls_cipher_set_padding_mode(&c, MBEDTLS_PADDING_PKCS7);
    if (!r) r = mbedtls_cipher_set_iv(&c, iv, 8);
    if (!r) r = mbedtls_cipher_reset(&c);
    if (!r) r = mbedtls_cipher_update(&c, data, len, out, &n1);
    if (!r) r = mbedtls_cipher_finish(&c, out + n1, &n2);
    mbedtls_cipher_free(&c);
    if (r) goto bad;
    *outLen = n1 + n2;
    return out;
  }
bad:
  x->wrongPassword = 1;
  x->error = "wrong password";
  free(out);
  return NULL;
}

static int parse_key(Pfx* x, const unsigned char* der, size_t len) {
  if (x->haveKey) return 0; /* first key wins; we match certificates against it */
  if (mbedtls_pk_parse_key(x->key, der, len, NULL, 0, x->rng, x->rngCtx) != 0) {
    x->error = "cannot read the private key in the .pfx file";
    return -1;
  }
  x->haveKey = 1;
  return 0;
}

static int parse_safe_contents(Pfx* x, unsigned char* p, const unsigned char* end, int depth);

static int parse_bag(Pfx* x, unsigned char* p, const unsigned char* end, int depth) {
  size_t len;
  mbedtls_asn1_buf oid;
  if (mbedtls_asn1_get_tag(&p, end, &oid.len, MBEDTLS_ASN1_OID)) return -1;
  oid.p = p;
  p += oid.len;
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0)) return -1;
  const unsigned char* vend = p + len;
  if (IS_OID(&oid, OID_P12_KEYBAG)) {
    unsigned char* start = p;
    if (mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) return -1;
    return parse_key(x, start, (size_t)(p + len - start));
  }
  if (IS_OID(&oid, OID_P12_SHROUDED)) {
    /* EncryptedPrivateKeyInfo ::= SEQUENCE { AlgorithmIdentifier, OCTET STRING } */
    mbedtls_asn1_buf alg, params;
    if (mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
        mbedtls_asn1_get_alg(&p, vend, &alg, &params) ||
        mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_OCTET_STRING))
      return -1;
    size_t n;
    unsigned char* plain = decrypt(x, &alg, &params, p, len, &n);
    if (!plain) return -2;
    int r = parse_key(x, plain, n);
    mbedtls_platform_zeroize(plain, n);
    free(plain);
    return r;
  }
  if (IS_OID(&oid, OID_P12_CERTBAG)) {
    /* CertBag ::= SEQUENCE { certId OID, certValue [0] EXPLICIT OCTET STRING } */
    mbedtls_asn1_buf cid;
    if (mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
        mbedtls_asn1_get_tag(&p, vend, &cid.len, MBEDTLS_ASN1_OID))
      return -1;
    cid.p = p;
    p += cid.len;
    if (!IS_OID(&cid, OID_X509_CERT)) return 0; /* SDSI certificates: ignore */
    if (mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0) ||
        mbedtls_asn1_get_tag(&p, vend, &len, MBEDTLS_ASN1_OCTET_STRING))
      return -1;
    if (mbedtls_x509_crt_parse_der(x->certs, p, len) != 0) x->error = "a certificate in the .pfx file is damaged";
    return 0;
  }
  if (IS_OID(&oid, OID_P12_SAFECONTENTS)) return parse_safe_contents(x, p, vend, depth + 1);
  return 0; /* CRL bags, secret bags: not needed */
}

static int parse_safe_contents(Pfx* x, unsigned char* p, const unsigned char* end, int depth) {
  size_t len;
  if (depth > 4) return -1;
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) return -1;
  end = p + len;
  while (p < end) {
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) return -1;
    int r = parse_bag(x, p, p + len, depth);
    if (r) return r;
    p += len;
  }
  return 0;
}

/* Verifies the HMAC over the authenticated safe. 0 ok, 1 mismatch, -1 malformed/unsupported. */
static int check_mac(Pfx* x, unsigned char* p, const unsigned char* end, const unsigned char* data, size_t dataLen,
                     const unsigned char* pwd, size_t pwdLen) {
  size_t len;
  mbedtls_asn1_buf alg, params;
  mbedtls_md_type_t md;
  /* MacData ::= SEQUENCE { mac DigestInfo, macSalt OCTET STRING, iterations INTEGER DEFAULT 1 } */
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) return -1;
  end = p + len;
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
      mbedtls_asn1_get_alg(&p, end, &alg, &params))
    return -1;
  if (mbedtls_oid_get_md_alg(&alg, &md)) {
    x->error = "the .pfx file uses an integrity algorithm this plugin does not support";
    return -1;
  }
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_OCTET_STRING)) return -1;
  const unsigned char* digest = p;
  size_t digestLen = len;
  p += len;
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_OCTET_STRING)) return -1;
  const unsigned char* salt = p;
  size_t saltLen = len;
  p += len;
  int iter = 1;
  if (p < end && mbedtls_asn1_get_int(&p, end, &iter)) return -1;
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(md);
  unsigned char key[64], mac[64];
  size_t n = mbedtls_md_get_size(info);
  if (digestLen != n || p12_kdf(md, pwd, pwdLen, salt, saltLen, iter, 3, key, n) ||
      mbedtls_md_hmac(info, key, n, data, dataLen, mac))
    return -1;
  return memcmp(mac, digest, n) == 0 ? 0 : 1;
}

/* Loads a PFX. On success the signing certificate (the one matching the key) is the first
 * in `chain`, followed by the other certificates of the file. Returns 0, or 1 for a wrong
 * password, or 2 for any other error (message in err). */
int ep_pfx_load(const unsigned char* der, size_t derLen, const char* password, mbedtls_pk_context* key,
                mbedtls_x509_crt* chain, int (*rng)(void*, unsigned char*, size_t), void* rngCtx, char* err,
                int errLen) {
  Pfx x;
  memset(&x, 0, sizeof x);
  if (!password) password = "";
  x.utf8 = (const unsigned char*)password;
  x.utf8Len = strlen(password);
  x.bmp = to_bmp(password, &x.bmpLen);
  x.key = key;
  x.rng = rng;
  x.rngCtx = rngCtx;
  mbedtls_x509_crt all;
  mbedtls_x509_crt_init(&all);
  x.certs = &all;
  int result = 2;
  unsigned char* p = (unsigned char*)der;
  const unsigned char* end = der + derLen;
  size_t len;
  int version;
  mbedtls_asn1_buf oid;
  if (!x.bmp) goto out;
  /* PFX ::= SEQUENCE { version, authSafe ContentInfo, macData MacData OPTIONAL } */
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) {
    x.error = "not a .pfx/.p12 file (or it uses BER encoding, which is not supported)";
    goto out;
  }
  end = p + len;
  if (mbedtls_asn1_get_int(&p, end, &version) || version != 3 ||
      mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) {
    x.error = "not a .pfx/.p12 file";
    goto out;
  }
  {
    unsigned char* ci = p;
    const unsigned char* ciEnd = p + len;
    p += len;
    if (mbedtls_asn1_get_tag(&ci, ciEnd, &oid.len, MBEDTLS_ASN1_OID)) goto damaged;
    oid.p = ci;
    ci += oid.len;
    if (!IS_OID(&oid, OID_DATA)) {
      x.error = "the .pfx file uses public-key protection, which is not supported";
      goto out;
    }
    if (mbedtls_asn1_get_tag(&ci, ciEnd, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0) ||
        mbedtls_asn1_get_tag(&ci, ciEnd, &len, MBEDTLS_ASN1_OCTET_STRING))
      goto damaged;
    unsigned char* safe = ci;
    size_t safeLen = len;
    if (p < end) { /* MacData */
      int m = check_mac(&x, p, end, safe, safeLen, x.bmp, x.bmpLen);
      if (m == 1 && x.utf8Len == 0) { /* some tools write an empty password without the 00 00 */
        m = check_mac(&x, p, end, safe, safeLen, x.bmp, 0);
        if (m == 0) x.bmpLen = 0;
      }
      if (m == 1) {
        x.wrongPassword = 1;
        x.error = "wrong password";
        goto out;
      }
      if (m < 0) goto damaged;
    }
    /* AuthenticatedSafe ::= SEQUENCE OF ContentInfo */
    unsigned char* q = safe;
    const unsigned char* qEnd = safe + safeLen;
    if (mbedtls_asn1_get_tag(&q, qEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto damaged;
    qEnd = q + len;
    while (q < qEnd) {
      if (mbedtls_asn1_get_tag(&q, qEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto damaged;
      unsigned char* c = q;
      const unsigned char* cEnd = q + len;
      q += len;
      if (mbedtls_asn1_get_tag(&c, cEnd, &oid.len, MBEDTLS_ASN1_OID)) goto damaged;
      oid.p = c;
      c += oid.len;
      if (mbedtls_asn1_get_tag(&c, cEnd, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0))
        goto damaged;
      int r;
      if (IS_OID(&oid, OID_DATA)) {
        if (mbedtls_asn1_get_tag(&c, cEnd, &len, MBEDTLS_ASN1_OCTET_STRING)) goto damaged;
        r = parse_safe_contents(&x, c, c + len, 0);
      } else if (IS_OID(&oid, OID_ENCRYPTED_DATA)) {
        /* EncryptedData ::= SEQUENCE { version, EncryptedContentInfo ::= SEQUENCE {
         *   contentType, AlgorithmIdentifier, [0] IMPLICIT OCTET STRING } } */
        mbedtls_asn1_buf alg, params, ctype;
        int v;
        if (mbedtls_asn1_get_tag(&c, cEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
            mbedtls_asn1_get_int(&c, cEnd, &v) ||
            mbedtls_asn1_get_tag(&c, cEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) ||
            mbedtls_asn1_get_tag(&c, cEnd, &ctype.len, MBEDTLS_ASN1_OID))
          goto damaged;
        c += ctype.len;
        if (mbedtls_asn1_get_alg(&c, cEnd, &alg, &params) ||
            mbedtls_asn1_get_tag(&c, cEnd, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | 0))
          goto damaged;
        size_t n;
        unsigned char* plain = decrypt(&x, &alg, &params, c, len, &n);
        if (!plain) goto out;
        r = parse_safe_contents(&x, plain, plain + n, 0);
        free(plain);
      } else {
        x.error = "the .pfx file uses public-key encryption, which is not supported";
        goto out;
      }
      if (r == -2) goto out;
      if (r) goto damaged;
    }
  }
  if (!x.haveKey) {
    x.error = "the .pfx file contains no private key";
    goto out;
  }
  {
    /* The signing certificate is the one whose public key matches the private key. */
    mbedtls_x509_crt* signer = NULL;
    for (mbedtls_x509_crt* c = &all; c && c->raw.p; c = c->next)
      if (mbedtls_pk_check_pair(&c->pk, key, rng, rngCtx) == 0) {
        signer = c;
        break;
      }
    if (!signer) {
      x.error = "the .pfx file contains no certificate for its private key";
      goto out;
    }
    if (mbedtls_x509_crt_parse_der(chain, signer->raw.p, signer->raw.len)) goto damaged;
    for (mbedtls_x509_crt* c = &all; c && c->raw.p; c = c->next)
      if (c != signer) mbedtls_x509_crt_parse_der(chain, c->raw.p, c->raw.len);
  }
  result = 0;
  goto out;
damaged:
  if (!x.error) x.error = "damaged .pfx file";
out:
  if (result && x.wrongPassword) result = 1;
  if (result) set_err(err, errLen, x.error ? x.error : "cannot read the .pfx file");
  mbedtls_x509_crt_free(&all);
  if (x.bmp) {
    mbedtls_platform_zeroize(x.bmp, x.bmpLen);
    free(x.bmp);
  }
  return result;
}
