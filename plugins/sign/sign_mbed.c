/* EasyPdf Editor "sign" plugin, Mbed TLS backend (Linux, macOS).
 *
 * sign():   .pfx/.p12 file (pkcs12.c) or a PKCS#11 token (pkcs11.c) -> detached CMS
 *           SignedData, SHA-256, signed attributes contentType, signingTime,
 *           messageDigest and ESS signing-certificate-v2 (RFC 5035), signer chain included.
 * verify(): detached CMS (and the adbe.pkcs7.sha1 variant), RSA PKCS#1 v1.5 / PSS and
 *           ECDSA; the chain is checked against the system's CA bundle (plus the file
 *           named by EASYPDF_SIGN_TRUST, used by the tests). */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include <mbedtls/asn1.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/md.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/rsa.h>
#include <mbedtls/x509_crt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sign_common.h"
#include "sign_mbed.h"

int mbedtls_x509_get_rsassa_pss_params(const mbedtls_x509_buf* params, mbedtls_md_type_t* md_alg,
                                       mbedtls_md_type_t* mgf_md, int* salt_len);

/* ------------------------------------------------------------------ random numbers */
static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_drbg;
static int g_rngReady;

int ep_rng(void* ctx, unsigned char* out, size_t len) {
  (void)ctx;
  if (!g_rngReady) {
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_drbg);
    if (mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy, (const unsigned char*)"easypdf-sign", 12))
      return -1;
    g_rngReady = 1;
  }
  return mbedtls_ctr_drbg_random(&g_drbg, out, len);
}

/* ------------------------------------------------------------------ names and times */
void ep_dn_string(const mbedtls_x509_name* name, Buf* out) {
  const mbedtls_x509_name* items[64];
  int n = 0;
  for (const mbedtls_x509_name* x = name; x && n < 64; x = x->next)
    if (x->oid.p) items[n++] = x;
  for (int i = n - 1; i >= 0; --i) { /* most specific first: CN=..., O=..., C=... */
    const mbedtls_x509_name* x = items[i];
    const char* key = NULL;
    char num[64];
    if (mbedtls_oid_get_attr_short_name(&x->oid, &key) != 0) {
      if (mbedtls_oid_get_numeric_string(num, sizeof num, &x->oid) < 0) continue;
      key = num;
    }
    Buf v = {0};
    if (x->val.tag == MBEDTLS_ASN1_BMP_STRING) {
      bmp_to_utf8(&v, x->val.p, x->val.len);
    } else if (x->val.tag == MBEDTLS_ASN1_T61_STRING) {
      for (size_t k = 0; k < x->val.len; ++k) {
        unsigned char c = x->val.p[k];
        if (c < 0x80) {
          buf_byte(&v, c);
        } else {
          buf_byte(&v, (unsigned char)(0xC0 | (c >> 6)));
          buf_byte(&v, (unsigned char)(0x80 | (c & 0x3F)));
        }
      }
    } else {
      buf_add(&v, x->val.p, x->val.len);
    }
    dn_append(out, key, v.p ? (const char*)v.p : "", v.n);
    buf_free(&v);
  }
  buf_byte(out, 0);
}

static void x509_time_iso(const mbedtls_x509_time* t, char* out, size_t n) {
  iso_time(out, n, t->year, t->mon, t->day, t->hour, t->min, t->sec);
}

/* UTCTime / GeneralizedTime content -> ISO 8601. */
static void asn1_time_iso(int tag, const unsigned char* p, size_t len, char* out, size_t n) {
  char s[32];
  out[0] = 0;
  if (len >= sizeof s) return;
  memcpy(s, p, len);
  s[len] = 0;
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
  if (tag == MBEDTLS_ASN1_UTC_TIME) {
    if (sscanf(s, "%2d%2d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi, &sec) < 5) return;
    y += y < 50 ? 2000 : 1900;
  } else {
    if (sscanf(s, "%4d%2d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi, &sec) < 5) return;
  }
  iso_time(out, n, y, mo, d, h, mi, sec);
}

/* ------------------------------------------------------------------ CMS writer */
int ep_cms_build(const mbedtls_x509_crt* chain, const unsigned char* data, size_t size, int isEc,
                 int (*signHash)(void* ctx, const unsigned char hash[32], Buf* sig, char* err, int errLen),
                 void* ctx, Buf* out, char* err, int errLen) {
  const mbedtls_x509_crt* signer = chain;
  unsigned char digest[32], certHash[32], attrHash[32];
  if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), data, size, digest) ||
      mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), signer->raw.p, signer->raw.len, certHash)) {
    set_err(err, errLen, "hashing failed");
    return -1;
  }
  /* signed attributes */
  Buf attrs[4];
  memset(attrs, 0, sizeof attrs);
  Buf v = {0}, set = {0};
  der_oid(&v, OID_DATA, OIDLEN(OID_DATA));
  der_oid(&attrs[0], OID_CONTENT_TYPE, OIDLEN(OID_CONTENT_TYPE));
  der_wrap(&attrs[0], 0x31, &v);
  der_wrap(&set, 0x30, &attrs[0]);
  attrs[0] = set;
  memset(&set, 0, sizeof set);

  der_time(&v, (int64_t)time(NULL));
  der_oid(&set, OID_SIGNING_TIME, OIDLEN(OID_SIGNING_TIME));
  der_wrap(&set, 0x31, &v);
  der_wrap(&attrs[1], 0x30, &set);

  der_tlv(&v, 0x04, digest, 32);
  der_oid(&set, OID_MESSAGE_DIGEST, OIDLEN(OID_MESSAGE_DIGEST));
  der_wrap(&set, 0x31, &v);
  der_wrap(&attrs[2], 0x30, &set);

  der_signing_cert_v2(&v, certHash);
  der_oid(&set, OID_SIGNING_CERT_V2, OIDLEN(OID_SIGNING_CERT_V2));
  der_wrap(&set, 0x31, &v);
  der_wrap(&attrs[3], 0x30, &set);

  Buf signedAttrs = {0};
  der_set_of(&signedAttrs, attrs, 4);  /* tag 0x31: the form that is hashed */
  if (signedAttrs.oom ||
      mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), signedAttrs.p, signedAttrs.n, attrHash)) {
    buf_free(&signedAttrs);
    set_err(err, errLen, "out of memory");
    return -1;
  }
  Buf sig = {0};
  if (signHash(ctx, attrHash, &sig, err, errLen) != 0) {
    buf_free(&signedAttrs);
    buf_free(&sig);
    return -1;
  }
  /* SignerInfo */
  Buf si = {0}, t = {0};
  der_tlv(&si, 0x02, "\x01", 1);
  buf_add(&t, signer->issuer_raw.p, signer->issuer_raw.len);
  der_tlv(&t, 0x02, signer->serial.p, signer->serial.len);
  der_wrap(&si, 0x30, &t);
  der_alg(&si, OID_SHA256, OIDLEN(OID_SHA256), 0);
  signedAttrs.p[0] = 0xA0; /* [0] IMPLICIT in the SignerInfo */
  buf_add(&si, signedAttrs.p, signedAttrs.n);
  buf_free(&signedAttrs);
  if (isEc)
    der_alg(&si, OID_ECDSA_SHA256, OIDLEN(OID_ECDSA_SHA256), 0);
  else
    der_alg(&si, OID_RSA, OIDLEN(OID_RSA), 1);
  der_tlv(&si, 0x04, sig.p, sig.n);
  buf_free(&sig);
  Buf sis = {0}, sinfo = {0};
  der_wrap(&sinfo, 0x30, &si);
  der_wrap(&sis, 0x31, &sinfo);

  /* SignedData */
  Buf sd = {0};
  der_tlv(&sd, 0x02, "\x01", 1);
  Buf algs = {0};
  der_alg(&algs, OID_SHA256, OIDLEN(OID_SHA256), 0);
  der_wrap(&sd, 0x31, &algs);
  Buf eci = {0};
  der_oid(&eci, OID_DATA, OIDLEN(OID_DATA));
  der_wrap(&sd, 0x30, &eci);
  Buf certs = {0};
  for (const mbedtls_x509_crt* c = chain; c && c->raw.p; c = c->next) {
    int selfSigned = c != signer && c->subject_raw.len == c->issuer_raw.len &&
                     memcmp(c->subject_raw.p, c->issuer_raw.p, c->issuer_raw.len) == 0;
    if (!selfSigned) buf_add(&certs, c->raw.p, c->raw.len); /* roots come from the verifier's store */
  }
  der_wrap(&sd, 0xA0, &certs);
  buf_add(&sd, sis.p, sis.n);
  if (sis.oom) sd.oom = 1;
  buf_free(&sis);
  Buf sdSeq = {0}, ci = {0};
  der_wrap(&sdSeq, 0x30, &sd);
  der_oid(&ci, OID_SIGNED_DATA, OIDLEN(OID_SIGNED_DATA));
  der_wrap(&ci, 0xA0, &sdSeq);
  der_wrap(out, 0x30, &ci);
  if (out->oom) {
    set_err(err, errLen, "out of memory");
    return -1;
  }
  return 0;
}

/* Software key (from a .pfx file). */
static int sign_with_pk(void* ctx, const unsigned char hash[32], Buf* sig, char* err, int errLen) {
  mbedtls_pk_context* pk = (mbedtls_pk_context*)ctx;
  unsigned char s[MBEDTLS_PK_SIGNATURE_MAX_SIZE];
  size_t n = 0;
  if (mbedtls_pk_sign(pk, MBEDTLS_MD_SHA256, hash, 32, s, sizeof s, &n, ep_rng, NULL) != 0) {
    set_err(err, errLen, "signing with the private key failed");
    return -1;
  }
  buf_add(sig, s, n);
  return 0;
}

static int read_file(const char* path, unsigned char** data, size_t* len) {
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  Buf b = {0};
  unsigned char tmp[16384];
  size_t n;
  while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf_add(&b, tmp, n);
  fclose(f);
  if (b.oom) {
    buf_free(&b);
    return -1;
  }
  *data = b.p;
  *len = b.n;
  return 0;
}

/* Reads a .pfx (certId: PKCS#11 tokens are not supported yet). Free key and chain after. */
static int load_pfx(const char* certId, const char* pfxPath, const char* password, mbedtls_pk_context* key,
                    mbedtls_x509_crt* chain, char* err, int errLen) {
  mbedtls_pk_init(key);
  mbedtls_x509_crt_init(chain);
  if (certId && *certId) {
    set_err(err, errLen, "certificate not found");
    return -1;
  }
  if (!pfxPath || !*pfxPath) {
    set_err(err, errLen, "no certificate given");
    return -1;
  }
  unsigned char* der = NULL;
  size_t derLen = 0;
  if (read_file(pfxPath, &der, &derLen)) {
    set_err(err, errLen, "cannot read the .pfx/.p12 file");
    return -1;
  }
  int ret = ep_pfx_load(der, derLen, password, key, chain, ep_rng, NULL, err, errLen);
  mbedtls_platform_zeroize(der, derLen);
  free(der);
  return ret ? -1 : 0;
}

static int api_sign(const char* certId, const char* pfxPath, const char* password, const unsigned char* data,
                    size_t size, EpBuffer* cms, char* err, int errLen) {
  cms->data = NULL;
  cms->size = 0;
  if (certId && *certId) return ep_p11_sign(certId, password, data, size, cms, err, errLen);
  mbedtls_pk_context key;
  mbedtls_x509_crt chain;
  int ret = load_pfx(NULL, pfxPath, password, &key, &chain, err, errLen);
  if (ret == 0) {
    Buf out = {0};
    int isEc = mbedtls_pk_can_do(&key, MBEDTLS_PK_ECDSA);
    ret = ep_cms_build(&chain, data, size, isEc, sign_with_pk, &key, &out, err, errLen);
    if (ret == 0) {
      cms->data = out.p;
      cms->size = out.n;
    } else {
      buf_free(&out);
    }
  }
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&chain);
  return ret ? -1 : 0;
}

/* ------------------------------------------------------------------ verification */
static mbedtls_x509_crt g_trust;
static int g_trustLoaded, g_trustCount;

static void load_trust_file(const char* path) {
  unsigned char* d;
  size_t n;
  if (!path || read_file(path, &d, &n)) return;
  Buf b = {0};
  buf_add(&b, d, n);
  buf_byte(&b, 0); /* PEM parsing wants a terminated buffer */
  free(d);
  if (!b.oom) {
    if (mbedtls_x509_crt_parse(&g_trust, b.p, b.n) >= 0) {
      g_trustCount = 0;
      for (mbedtls_x509_crt* c = &g_trust; c && c->raw.p; c = c->next) ++g_trustCount;
    }
  }
  buf_free(&b);
}

static void load_trust(void) {
  if (g_trustLoaded) return;
  g_trustLoaded = 1;
  mbedtls_x509_crt_init(&g_trust);
  static const char* bundles[] = {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
                                  "/etc/ssl/ca-bundle.pem", "/etc/pki/tls/cacert.pem", "/etc/ssl/cert.pem", NULL};
  for (int i = 0; bundles[i]; ++i) {
    FILE* f = fopen(bundles[i], "rb");
    if (!f) continue;
    fclose(f);
    load_trust_file(bundles[i]);
    break;
  }
  load_trust_file(getenv("EASYPDF_SIGN_TRUST"));
}

typedef struct Attr {
  const unsigned char* p;
  size_t len;
  int tag;
} Attr;

static int sid_matches(const mbedtls_x509_crt* c, const unsigned char* issuer, size_t issuerLen,
                       const unsigned char* serial, size_t serialLen, const unsigned char* ski, size_t skiLen) {
  if (issuer)
    return c->issuer_raw.len == issuerLen && !memcmp(c->issuer_raw.p, issuer, issuerLen) &&
           c->serial.len == serialLen && !memcmp(c->serial.p, serial, serialLen);
  return ski && c->subject_key_id.len == skiLen && !memcmp(c->subject_key_id.p, ski, skiLen);
}

#define FAIL(msg)                                                    \
  do {                                                               \
    snprintf(info->message, sizeof info->message, "%s", msg);        \
    goto done;                                                       \
  } while (0)

/* Shared by verify (pinned NULL: signer from the CMS, chain against the system's roots) and
 * verifyWith (pinned: the signer must be exactly that certificate; no trust store). */
static int verify_impl(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                       const mbedtls_x509_crt* pinned, EpVerifyInfo* info) {
  memset(info, 0, sizeof *info);
  int parsed = -1;
  unsigned char* p = (unsigned char*)cms;
  const unsigned char* end = cms + cmsSize;
  size_t len;
  mbedtls_asn1_buf oid, digestAlg, sigAlg, sigParams, dummy;
  mbedtls_x509_crt certs, chain;
  mbedtls_x509_crt_init(&certs);
  mbedtls_x509_crt_init(&chain);
  const mbedtls_x509_crt* signer = NULL;
  const unsigned char* eContent = NULL;
  size_t eContentLen = 0;
  Attr md = {0}, st = {0};
  const unsigned char* attrs = NULL;
  size_t attrsLen = 0;
  const unsigned char *sidIssuer = NULL, *sidSerial = NULL, *sidSki = NULL;
  size_t sidIssuerLen = 0, sidSerialLen = 0, sidSkiLen = 0;
  const unsigned char* sig = NULL;
  size_t sigLen = 0;
  int ver;

  /* ContentInfo */
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
  end = p + len;
  if (mbedtls_asn1_get_tag(&p, end, &oid.len, MBEDTLS_ASN1_OID)) goto bad;
  oid.p = p;
  p += oid.len;
  if (oid.len != OIDLEN(OID_SIGNED_DATA) || memcmp(oid.p, OID_SIGNED_DATA, oid.len)) goto bad;
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0) ||
      mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE))
    goto bad;
  end = p + len;
  if (mbedtls_asn1_get_int(&p, end, &ver) ||
      mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SET))
    goto bad;
  p += len; /* digestAlgorithms: the SignerInfo names the one used */
  /* EncapsulatedContentInfo */
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
  {
    unsigned char* q = p;
    const unsigned char* qe = p + len;
    p += len;
    if (mbedtls_asn1_get_tag(&q, qe, &oid.len, MBEDTLS_ASN1_OID)) goto bad;
    q += oid.len;
    if (q < qe) {
      if (mbedtls_asn1_get_tag(&q, qe, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0) ||
          mbedtls_asn1_get_tag(&q, qe, &len, MBEDTLS_ASN1_OCTET_STRING))
        goto bad;
      eContent = q;
      eContentLen = len;
    }
  }
  if (p < end && *p == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0)) {
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0)) goto bad;
    const unsigned char* ce = p + len;
    while (p < ce) {
      unsigned char* c = p;
      if (mbedtls_asn1_get_tag(&c, ce, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
      size_t whole = (size_t)(c + len - p);
      mbedtls_x509_crt_parse_der(&certs, p, whole); /* skip what cannot be parsed */
      p += whole;
    }
  }
  if (p < end && *p == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 1)) {
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 1)) goto bad;
    p += len; /* CRLs */
  }
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SET)) goto bad;
  end = p + len;
  /* first SignerInfo */
  if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
  end = p + len;
  if (mbedtls_asn1_get_int(&p, end, &ver) || p >= end) goto bad;
  if (*p == (MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) {
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
    const unsigned char* se = p + len;
    sidIssuer = p;
    unsigned char* q = p;
    if (mbedtls_asn1_get_tag(&q, se, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
    q += len;
    sidIssuerLen = (size_t)(q - sidIssuer);
    if (mbedtls_asn1_get_tag(&q, se, &len, MBEDTLS_ASN1_INTEGER)) goto bad;
    sidSerial = q;
    sidSerialLen = len;
    p = (unsigned char*)se;
  } else {
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | 0)) goto bad;
    sidSki = p;
    sidSkiLen = len;
    p += len;
  }
  if (mbedtls_asn1_get_alg(&p, end, &digestAlg, &dummy)) goto bad;
  if (p < end && *p == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0)) {
    attrs = p;
    if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_ASN1_CONSTRUCTED | 0)) goto bad;
    attrsLen = (size_t)(p + len - attrs);
    const unsigned char* ae = p + len;
    while (p < ae) {
      if (mbedtls_asn1_get_tag(&p, ae, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE)) goto bad;
      unsigned char* a = p;
      const unsigned char* aEnd = p + len;
      p += len;
      if (mbedtls_asn1_get_tag(&a, aEnd, &oid.len, MBEDTLS_ASN1_OID)) goto bad;
      oid.p = a;
      a += oid.len;
      if (mbedtls_asn1_get_tag(&a, aEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SET) || len < 2) goto bad;
      Attr v = {a + 2, 0, a[0]};
      unsigned char* vp = a + 1;
      if (mbedtls_asn1_get_len(&vp, a + len, &v.len)) goto bad; /* the value stays inside its SET */
      v.p = vp;
      if (oid.len == OIDLEN(OID_MESSAGE_DIGEST) && !memcmp(oid.p, OID_MESSAGE_DIGEST, oid.len)) md = v;
      if (oid.len == OIDLEN(OID_SIGNING_TIME) && !memcmp(oid.p, OID_SIGNING_TIME, oid.len)) st = v;
    }
  }
  if (mbedtls_asn1_get_alg(&p, end, &sigAlg, &sigParams) ||
      mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_OCTET_STRING))
    goto bad;
  sig = p;
  sigLen = len;
  parsed = 0;

  /* signer certificate */
  for (const mbedtls_x509_crt* c = &certs; c && c->raw.p; c = c->next) {
    if (sid_matches(c, sidIssuer, sidIssuerLen, sidSerial, sidSerialLen, sidSki, sidSkiLen)) {
      signer = c;
      break;
    }
  }
  if (pinned) {
    /* The pinned certificate is the only one accepted: an embedded copy must be byte-for-byte
     * the same, and the SignerInfo must name it. The math below then uses the pinned key. */
    if ((signer && (signer->raw.len != pinned->raw.len || memcmp(signer->raw.p, pinned->raw.p, pinned->raw.len))) ||
        !sid_matches(pinned, sidIssuer, sidIssuerLen, sidSerial, sidSerialLen, sidSki, sidSkiLen))
      FAIL("the signature was made with another certificate");
    signer = pinned;
  }
  if (!signer) FAIL("the signature does not contain the signer's certificate");
  {
    Buf dn = {0};
    ep_dn_string(&signer->subject, &dn);
    if (dn.p) snprintf(info->signer, sizeof info->signer, "%s", (const char*)dn.p);
    buf_free(&dn);
  }
  if (st.p && (st.tag == MBEDTLS_ASN1_UTC_TIME || st.tag == MBEDTLS_ASN1_GENERALIZED_TIME))
    asn1_time_iso(st.tag, st.p, st.len, info->signingTime, sizeof info->signingTime);
  info->certExpired = mbedtls_x509_time_is_past(&signer->valid_to) || mbedtls_x509_time_is_future(&signer->valid_from);

  {
    mbedtls_md_type_t mdType;
    if (mbedtls_oid_get_md_alg(&digestAlg, &mdType)) FAIL("unsupported digest algorithm");
    const mbedtls_md_info_t* mdi = mbedtls_md_info_from_type(mdType);
    if (!mdi || mbedtls_md_get_size(mdi) > 64) FAIL("unsupported digest algorithm");
    /* verifyWith (seal files): detached SHA-2 only. With SHA-1 (adbe.pkcs7.sha1 or a SHA-1
     * digest), a document the same key once signed elsewhere could be made to collide with one. */
    if (pinned && (eContent || (mdType != MBEDTLS_MD_SHA256 && mdType != MBEDTLS_MD_SHA384 &&
                                mdType != MBEDTLS_MD_SHA512)))
      FAIL("only detached SHA-256/384/512 signatures are accepted here");
    unsigned char h[64], h2[64];
    size_t hl = mbedtls_md_get_size(mdi);
    /* the signed content: the PDF bytes, or for adbe.pkcs7.sha1 their SHA-1 digest */
    const unsigned char* content = data;
    size_t contentLen = size;
    if (eContent) {
      unsigned char s1[20];
      mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), data, size, s1);
      if (eContentLen != 20 || memcmp(eContent, s1, 20)) FAIL("the document digest does not match");
      content = eContent;
      contentLen = eContentLen;
    }
    mbedtls_md(mdi, content, contentLen, h);
    if (attrs) {
      if (!md.p || md.tag != MBEDTLS_ASN1_OCTET_STRING || md.len != hl || memcmp(md.p, h, hl))
        FAIL("the document was changed after it was signed (digest mismatch)");
      /* the signature covers the attributes encoded as a SET */
      unsigned char* copy = (unsigned char*)malloc(attrsLen);
      if (!copy) FAIL("out of memory");
      memcpy(copy, attrs, attrsLen);
      copy[0] = MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SET;
      mbedtls_md(mdi, copy, attrsLen, h2);
      free(copy);
    } else {
      memcpy(h2, h, hl);
    }
    mbedtls_pk_type_t pkType = MBEDTLS_PK_NONE;
    mbedtls_md_type_t sigMd = mdType;
    int r;
    if (mbedtls_oid_get_sig_alg(&sigAlg, &sigMd, &pkType) != 0 && mbedtls_oid_get_pk_alg(&sigAlg, &pkType) != 0)
      FAIL("unsupported signature algorithm");
    if (pkType == MBEDTLS_PK_RSASSA_PSS) {
      mbedtls_md_type_t pssMd, mgfMd;
      int saltLen;
      if (mbedtls_x509_get_rsassa_pss_params(&sigParams, &pssMd, &mgfMd, &saltLen))
        FAIL("unsupported RSA-PSS parameters");
      mbedtls_pk_rsassa_pss_options opt = {mgfMd, MBEDTLS_RSA_SALT_LEN_ANY};
      r = mbedtls_pk_verify_ext(MBEDTLS_PK_RSASSA_PSS, &opt, (mbedtls_pk_context*)&signer->pk, mdType, h2, hl, sig,
                                sigLen);
    } else {
      r = mbedtls_pk_verify((mbedtls_pk_context*)&signer->pk, mdType, h2, hl, sig, sigLen);
    }
    if (r != 0) FAIL("the signature does not match the signer's certificate");
    info->signatureValid = 1;
  }
  if (pinned) { /* the pin is the trust anchor */
    info->certTrusted = 1;
    if (info->certExpired)
      snprintf(info->message, sizeof info->message, "the signer's certificate has expired or is not yet valid");
    goto done;
  }
  /* certificate chain */
  {
    load_trust();
    mbedtls_x509_crt_parse_der(&chain, signer->raw.p, signer->raw.len);
    for (const mbedtls_x509_crt* c = &certs; c && c->raw.p; c = c->next)
      if (c != signer) mbedtls_x509_crt_parse_der(&chain, c->raw.p, c->raw.len);
    mbedtls_x509_crt_profile prof = {0};
    prof.allowed_mds = MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA1) | MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA224) |
                       MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA256) | MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA384) |
                       MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA512);
    prof.allowed_pks = 0x0FFFFFFF;
    prof.allowed_curves = 0x0FFFFFFF;
    prof.rsa_min_bitlen = 1024;
    uint32_t flags = 0;
    if (g_trustCount == 0) {
      snprintf(info->message, sizeof info->message, "no trusted root certificates were found on this system");
    } else {
      mbedtls_x509_crt_verify_with_profile(&chain, &g_trust, NULL, &prof, NULL, &flags, NULL, NULL);
      uint32_t timeFlags = MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE;
      info->certTrusted = (flags & ~timeFlags) == 0;
      if (!info->certTrusted)
        snprintf(info->message, sizeof info->message, "%s",
                 (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) ? "the signer's certificate is not from a trusted authority"
                                                            : "the signer's certificate chain is not valid");
      else if (info->certExpired)
        snprintf(info->message, sizeof info->message, "the signer's certificate has expired or is not yet valid");
    }
  }
done:
  mbedtls_x509_crt_free(&certs);
  mbedtls_x509_crt_free(&chain);
  return parsed;
bad:
  snprintf(info->message, sizeof info->message, "the signature data (CMS) cannot be read");
  goto done;
}

static int api_verify(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                      EpVerifyInfo* info) {
  return verify_impl(cms, cmsSize, data, size, NULL, info);
}

static int api_verify_with(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                           const unsigned char* certDer, size_t derSize, EpVerifyInfo* info) {
  mbedtls_x509_crt pin;
  mbedtls_x509_crt_init(&pin);
  int ret;
  if (!certDer || mbedtls_x509_crt_parse_der(&pin, certDer, derSize) != 0) {
    memset(info, 0, sizeof *info);
    snprintf(info->message, sizeof info->message, "the expected signer certificate cannot be read");
    ret = -1;
  } else {
    ret = verify_impl(cms, cmsSize, data, size, &pin, info);
  }
  mbedtls_x509_crt_free(&pin);
  return ret;
}

/* ------------------------------------------------------------------ keys for protected seals */
/* RSA-OAEP with SHA-256 (MGF1-SHA-256, empty label), as CNG's BCRYPT_PAD_OAEP + SHA-256 on
 * Windows, so a secret encrypted on one platform opens on the other. */
static mbedtls_rsa_context* oaep_key(mbedtls_pk_context* pk, char* err, int errLen) {
  if (mbedtls_pk_get_type(pk) != MBEDTLS_PK_RSA) {
    set_err(err, errLen, "this certificate has no RSA key (protected seals need RSA keys only)");
    return NULL;
  }
  mbedtls_rsa_context* rsa = mbedtls_pk_rsa(*pk);
  if (mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA256) != 0) {
    set_err(err, errLen, "RSA-OAEP is not available");
    return NULL;
  }
  return rsa;
}

static int api_cert_der(const char* certId, const char* pfxPath, const char* password, EpBuffer* der, char* err,
                        int errLen) {
  der->data = NULL;
  der->size = 0;
  mbedtls_pk_context key;
  mbedtls_x509_crt chain;
  int ret = load_pfx(certId, pfxPath, password, &key, &chain, err, errLen);
  if (ret == 0) {
    der->data = (unsigned char*)malloc(chain.raw.len);
    if (der->data) {
      memcpy(der->data, chain.raw.p, chain.raw.len); /* the signer: ep_pfx_load puts it first */
      der->size = chain.raw.len;
    } else {
      set_err(err, errLen, "out of memory");
      ret = -1;
    }
  }
  mbedtls_pk_free(&key); /* zeroizes the private key */
  mbedtls_x509_crt_free(&chain);
  return ret;
}

static int api_encrypt_to(const unsigned char* certDer, size_t derSize, const unsigned char* in, size_t inSize,
                          EpBuffer* out, char* err, int errLen) {
  out->data = NULL;
  out->size = 0;
  mbedtls_x509_crt c;
  mbedtls_x509_crt_init(&c);
  int ret = -1;
  mbedtls_rsa_context* rsa;
  if (!certDer || mbedtls_x509_crt_parse_der(&c, certDer, derSize) != 0) {
    set_err(err, errLen, "not a certificate");
  } else if ((rsa = oaep_key(&c.pk, err, errLen)) != NULL) {
    size_t k = mbedtls_rsa_get_len(rsa);
    if (!in || inSize == 0 || k < 2 * 32 + 2 || inSize > k - 2 * 32 - 2) {
      set_err(err, errLen, "the secret is too long for this key");
    } else if ((out->data = (unsigned char*)malloc(k)) == NULL) {
      set_err(err, errLen, "out of memory");
    } else if (mbedtls_rsa_rsaes_oaep_encrypt(rsa, ep_rng, NULL, NULL, 0, inSize, in, out->data) != 0) {
      set_err(err, errLen, "encryption failed");
      free(out->data);
      out->data = NULL;
    } else {
      out->size = k;
      ret = 0;
    }
  }
  mbedtls_x509_crt_free(&c);
  return ret;
}

static int api_decrypt(const char* certId, const char* pfxPath, const char* password, const unsigned char* in,
                       size_t inSize, EpBuffer* out, char* err, int errLen) {
  out->data = NULL;
  out->size = 0;
  mbedtls_pk_context key;
  mbedtls_x509_crt chain;
  int ret = load_pfx(certId, pfxPath, password, &key, &chain, err, errLen);
  mbedtls_rsa_context* rsa = ret == 0 ? oaep_key(&key, err, errLen) : NULL;
  ret = -1;
  if (rsa) {
    unsigned char plain[MBEDTLS_MPI_MAX_SIZE];
    size_t n = 0;
    if (!in || inSize != mbedtls_rsa_get_len(rsa)) {
      set_err(err, errLen, "the data was not encrypted to this key");
    } else if (mbedtls_rsa_rsaes_oaep_decrypt(rsa, ep_rng, NULL, NULL, 0, &n, in, plain, sizeof plain) != 0) {
      set_err(err, errLen, "the data cannot be decrypted with this key (another key, or damaged)");
    } else if ((out->data = (unsigned char*)malloc(n ? n : 1)) == NULL) {
      set_err(err, errLen, "out of memory");
    } else {
      memcpy(out->data, plain, n);
      out->size = n;
      ret = 0;
    }
    mbedtls_platform_zeroize(plain, sizeof plain);
  }
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&chain);
  return ret;
}

static int api_list(EpCert** certs, int* count, char* err, int errLen) {
  return ep_p11_list(certs, count, err, errLen);
}

static void api_free_certs(EpCert* certs, int count) { free_cert_array(certs, count); }

static void api_free_buffer(EpBuffer* b) {
  if (!b) return;
  if (b->data) mbedtls_platform_zeroize(b->data, b->size); /* may hold a decrypted secret */
  free(b->data);
  b->data = NULL;
  b->size = 0;
}

/* createKey is Windows only: a non-exportable key needs a TPM or a token, and talking to a TPM
 * here would need extra libraries (nothing may be installed). */
static const EpSignApi kApi = {api_list,     api_free_certs, api_sign,    api_verify,      api_free_buffer,
                               api_cert_der, api_encrypt_to, api_decrypt, api_verify_with, NULL};
static const EpPlugin kPlugin = {EP_ABI_VERSION, EP_KIND_SIGN, "sign", "Digital signatures", "1.0",
                                 "Mbed TLS Apache-2.0", &kApi};

EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  ep_p11_set_host(host);
  return &kPlugin;
}
