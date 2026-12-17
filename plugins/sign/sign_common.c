/* Helpers shared by the sign plugin backends. See sign_common.h. */
#include "sign_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void buf_free(Buf* b) {
  free(b->p);
  b->p = NULL;
  b->n = b->cap = 0;
}

void buf_add(Buf* b, const void* data, size_t len) {
  if (b->oom || len == 0) return;
  if (b->n + len > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 256;
    while (cap < b->n + len) cap *= 2;
    unsigned char* p = (unsigned char*)realloc(b->p, cap);
    if (!p) {
      b->oom = 1;
      return;
    }
    b->p = p;
    b->cap = cap;
  }
  memcpy(b->p + b->n, data, len);
  b->n += len;
}

void buf_byte(Buf* b, unsigned char c) { buf_add(b, &c, 1); }

void der_header(Buf* out, unsigned char tag, size_t len) {
  unsigned char h[6];
  int n = 0;
  h[n++] = tag;
  if (len < 0x80) {
    h[n++] = (unsigned char)len;
  } else {
    int bytes = len > 0xFFFFFF ? 4 : len > 0xFFFF ? 3 : len > 0xFF ? 2 : 1;
    h[n++] = (unsigned char)(0x80 | bytes);
    for (int i = bytes - 1; i >= 0; --i) h[n++] = (unsigned char)(len >> (8 * i));
  }
  buf_add(out, h, (size_t)n);
}

void der_tlv(Buf* out, unsigned char tag, const void* content, size_t len) {
  der_header(out, tag, len);
  buf_add(out, content, len);
}

void der_wrap(Buf* out, unsigned char tag, Buf* in) {
  if (in->oom) out->oom = 1;
  der_tlv(out, tag, in->p, in->n);
  buf_free(in);
}

void der_oid(Buf* out, const char* oid, size_t len) { der_tlv(out, 0x06, oid, len); }

void der_alg(Buf* out, const char* oid, size_t len, int withNull) {
  Buf a = {0};
  der_oid(&a, oid, len);
  if (withNull) der_tlv(&a, 0x05, NULL, 0);
  der_wrap(out, 0x30, &a);
}

static int cmp_der(const void* x, const void* y) {
  const Buf* a = (const Buf*)x;
  const Buf* b = (const Buf*)y;
  size_t n = a->n < b->n ? a->n : b->n;
  int c = memcmp(a->p, b->p, n);
  if (c) return c;
  return a->n < b->n ? -1 : a->n > b->n ? 1 : 0;
}

void der_set_of(Buf* out, Buf* items, int count) {
  qsort(items, (size_t)count, sizeof(Buf), cmp_der);
  Buf s = {0};
  for (int i = 0; i < count; ++i) {
    if (items[i].oom) s.oom = 1;
    buf_add(&s, items[i].p, items[i].n);
    buf_free(&items[i]);
  }
  der_wrap(out, 0x31, &s);
}

void der_time(Buf* out, int64_t t) {
  time_t tt = (time_t)t;
  struct tm tm;
#ifdef _WIN32
  gmtime_s(&tm, &tt);
#else
  gmtime_r(&tt, &tm);
#endif
  char s[40];
  int year = tm.tm_year + 1900;
  if (year >= 1950 && year < 2050) {
    snprintf(s, sizeof s, "%02d%02d%02d%02d%02d%02dZ", year % 100, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
             tm.tm_min, tm.tm_sec);
    der_tlv(out, 0x17, s, strlen(s));
  } else {
    snprintf(s, sizeof s, "%04d%02d%02d%02d%02d%02dZ", year, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
             tm.tm_min, tm.tm_sec);
    der_tlv(out, 0x18, s, strlen(s));
  }
}

void der_signing_cert_v2(Buf* out, const unsigned char sha256[32]) {
  Buf id = {0}, ids = {0}, sc = {0};
  der_tlv(&id, 0x04, sha256, 32);  /* ESSCertIDv2 { certHash } */
  der_wrap(&ids, 0x30, &id);
  der_wrap(&sc, 0x30, &ids);       /* certs SEQUENCE OF ESSCertIDv2 */
  der_wrap(out, 0x30, &sc);        /* SigningCertificateV2 */
}

void set_err(char* err, int errLen, const char* msg) {
  if (!err || errLen <= 0) return;
  size_t n = strlen(msg);
  if (n >= (size_t)errLen) n = (size_t)errLen - 1;
  /* do not cut a UTF-8 sequence in half */
  while (n > 0 && ((unsigned char)msg[n] & 0xC0) == 0x80) --n;
  memcpy(err, msg, n);
  err[n] = 0;
}

char* ep_strdup(const char* s) {
  if (!s) s = "";
  size_t n = strlen(s) + 1;
  char* d = (char*)malloc(n);
  if (d) memcpy(d, s, n);
  return d;
}

void iso_time(char* out, size_t n, int y, int mo, int d, int h, int mi, int s) {
  snprintf(out, n, "%04d-%02d-%02dT%02d:%02d:%02dZ", y, mo, d, h, mi, s);
}

void free_cert_array(EpCert* certs, int count) {
  if (!certs) return;
  for (int i = 0; i < count; ++i) {
    free((void*)certs[i].id);
    free((void*)certs[i].subject);
    free((void*)certs[i].issuer);
    free((void*)certs[i].notBefore);
    free((void*)certs[i].notAfter);
  }
  free(certs);
}

void dn_append(Buf* out, const char* key, const char* value, size_t len) {
  if (out->n) buf_add(out, ", ", 2);
  buf_add(out, key, strlen(key));
  buf_byte(out, '=');
  buf_add(out, value, len);
}

void bmp_to_utf8(Buf* out, const unsigned char* s, size_t len) {
  for (size_t i = 0; i + 1 < len; i += 2) {
    unsigned c = ((unsigned)s[i] << 8) | s[i + 1];
    if (c >= 0xD800 && c < 0xDC00 && i + 3 < len) {
      unsigned c2 = ((unsigned)s[i + 2] << 8) | s[i + 3];
      if (c2 >= 0xDC00 && c2 < 0xE000) {
        c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);
        i += 2;
      }
    }
    unsigned char u[4];
    int n;
    if (c < 0x80) {
      u[0] = (unsigned char)c;
      n = 1;
    } else if (c < 0x800) {
      u[0] = (unsigned char)(0xC0 | (c >> 6));
      u[1] = (unsigned char)(0x80 | (c & 0x3F));
      n = 2;
    } else if (c < 0x10000) {
      u[0] = (unsigned char)(0xE0 | (c >> 12));
      u[1] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
      u[2] = (unsigned char)(0x80 | (c & 0x3F));
      n = 3;
    } else {
      u[0] = (unsigned char)(0xF0 | (c >> 18));
      u[1] = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
      u[2] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
      u[3] = (unsigned char)(0x80 | (c & 0x3F));
      n = 4;
    }
    buf_add(out, u, (size_t)n);
  }
}
