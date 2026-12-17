/* EasyPdf Editor "sign" plugin, Windows backend: CryptoAPI / CNG only, so it adds no
 * third-party code. Certificates come from the user's "Personal" store (smart cards and
 * USB tokens appear there through their minidriver) or from a .pfx/.p12 file that is
 * imported into a temporary in-memory store. CMS is built and checked by CryptMsg*. */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#include <ncrypt.h>
#include <bcrypt.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#include "sign_common.h"

#define ENC (X509_ASN_ENCODING | PKCS_7_ASN_ENCODING)
#ifndef PKCS12_NO_PERSIST_KEY
#define PKCS12_NO_PERSIST_KEY 0x00008000
#endif
#ifndef PKCS12_ALWAYS_CNG_KSP
#define PKCS12_ALWAYS_CNG_KSP 0x00000200
#endif
#ifndef CERT_NCRYPT_KEY_SPEC
#define CERT_NCRYPT_KEY_SPEC 0xFFFFFFFF
#endif
#define SIGNING_CERT_V2_OID "1.2.840.113549.1.9.16.2.47"

/* ------------------------------------------------------------------ strings */
static wchar_t* to_wide(const char* s) {
  if (!s) s = "";
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
  wchar_t* w = (wchar_t*)malloc(sizeof(wchar_t) * (n > 0 ? n : 1));
  if (!w) return NULL;
  if (n <= 0 || !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0;
  return w;
}

static void to_utf8(const wchar_t* w, char* out, size_t outLen) {
  if (!outLen) return;
  out[0] = 0;
  if (!w) return;
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)outLen, NULL, NULL);
  if (n <= 0) {
    /* too long: convert into a big buffer and cut at a character boundary */
    int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char* tmp = need > 0 ? (char*)malloc((size_t)need) : NULL;
    if (tmp && WideCharToMultiByte(CP_UTF8, 0, w, -1, tmp, need, NULL, NULL) > 0) set_err(out, (int)outLen, tmp);
    free(tmp);
  }
}

/* "CN=Alice 123, O=Example": most specific name first, like the Mbed TLS backend. */
static char* name_string(CERT_NAME_BLOB* name) {
  DWORD flags = CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG;
  DWORD n = CertNameToStrW(X509_ASN_ENCODING, name, flags, NULL, 0);
  wchar_t* w = (wchar_t*)malloc(sizeof(wchar_t) * (n ? n : 1));
  char* out = NULL;
  if (w) {
    w[0] = 0;
    CertNameToStrW(X509_ASN_ENCODING, name, flags, w, n);
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    out = (char*)malloc(len > 0 ? (size_t)len : 1);
    if (out && (len <= 0 || WideCharToMultiByte(CP_UTF8, 0, w, -1, out, len, NULL, NULL) <= 0)) out[0] = 0;
    free(w);
  }
  return out ? out : ep_strdup("");
}

static void file_time_iso(const FILETIME* ft, char* out, size_t n) {
  SYSTEMTIME st;
  out[0] = 0;
  if (FileTimeToSystemTime(ft, &st)) iso_time(out, n, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

/* Appends ": <system message>" for GetLastError() codes worth showing. */
static void set_err_code(char* err, int errLen, const char* msg, DWORD code) {
  char buf[512];
  wchar_t w[256];
  w[0] = 0;
  if (code && FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, w, 256, NULL)) {
    size_t l = wcslen(w);
    while (l && (w[l - 1] == L'\r' || w[l - 1] == L'\n' || w[l - 1] == L' ' || w[l - 1] == L'.')) w[--l] = 0;
  }
  char sys[300];
  to_utf8(w, sys, sizeof sys);
  if (sys[0])
    snprintf(buf, sizeof buf, "%s (%s)", msg, sys);
  else if (code)
    snprintf(buf, sizeof buf, "%s (error 0x%08lx)", msg, (unsigned long)code);
  else
    snprintf(buf, sizeof buf, "%s", msg);
  set_err(err, errLen, buf);
}

static void hex_of(const BYTE* p, DWORD n, char* out) {
  static const char k[] = "0123456789ABCDEF";
  for (DWORD i = 0; i < n; ++i) {
    out[2 * i] = k[p[i] >> 4];
    out[2 * i + 1] = k[p[i] & 15];
  }
  out[2 * n] = 0;
}

static int sha256(const BYTE* p, DWORD n, BYTE out[32]) {
  DWORD len = 32;
  return CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, NULL, p, n, out, &len) && len == 32;
}

/* ------------------------------------------------------------------ certificate list */
static int key_info(PCCERT_CONTEXT c, int* onHardware) {
  DWORD n = 0;
  *onHardware = 0;
  if (!CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, NULL, &n) || !n) return 0;
  CRYPT_KEY_PROV_INFO* ki = (CRYPT_KEY_PROV_INFO*)malloc(n);
  if (!ki) return 0;
  if (CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, ki, &n) && ki->pwszProvName) {
    /* "Microsoft Smart Card Key Storage Provider", "Microsoft Base Smart Card Crypto Provider",
     * vendor token providers ("eToken Base Cryptographic Provider", ...) */
    wchar_t lower[256];
    size_t i = 0;
    for (; ki->pwszProvName[i] && i + 1 < 256; ++i) lower[i] = towlower(ki->pwszProvName[i]);
    lower[i] = 0;
    *onHardware = wcsstr(lower, L"smart card") || wcsstr(lower, L"smartcard") || wcsstr(lower, L"token") ||
                  wcsstr(lower, L"hsm") || wcsstr(lower, L"pkcs");
  }
  free(ki);
  return 1;
}

static HCERTSTORE open_my_store(void) {
  return CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                       CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG,
                       L"MY");
}

static int api_list(EpCert** certs, int* count, char* err, int errLen) {
  *certs = NULL;
  *count = 0;
  HCERTSTORE store = open_my_store();
  if (!store) return 0; /* no personal store yet: no certificates */
  int cap = 0, n = 0;
  EpCert* list = NULL;
  PCCERT_CONTEXT c = NULL;
  while ((c = CertEnumCertificatesInStore(store, c)) != NULL) {
    int hw = 0;
    if (!key_info(c, &hw)) continue; /* only certificates we can sign with */
    BYTE thumb[20];
    DWORD tl = sizeof thumb;
    if (!CertGetCertificateContextProperty(c, CERT_SHA1_HASH_PROP_ID, thumb, &tl) || tl != 20) continue;
    if (n == cap) {
      int nc = cap ? cap * 2 : 8;
      EpCert* nl = (EpCert*)realloc(list, sizeof(EpCert) * (size_t)nc);
      if (!nl) break;
      list = nl;
      cap = nc;
    }
    char id[41], t[40];
    hex_of(thumb, 20, id);
    EpCert* e = &list[n++];
    memset(e, 0, sizeof *e);
    e->id = ep_strdup(id);
    e->subject = name_string(&c->pCertInfo->Subject);
    e->issuer = name_string(&c->pCertInfo->Issuer);
    file_time_iso(&c->pCertInfo->NotBefore, t, sizeof t);
    e->notBefore = ep_strdup(t);
    file_time_iso(&c->pCertInfo->NotAfter, t, sizeof t);
    e->notAfter = ep_strdup(t);
    e->hasPrivateKey = 1;
    e->onHardware = hw;
  }
  if (c) CertFreeCertificateContext(c);
  CertCloseStore(store, 0);
  (void)err;
  (void)errLen;
  *certs = list;
  *count = n;
  return 0;
}

static void api_free_certs(EpCert* certs, int count) { free_cert_array(certs, count); }

/* ------------------------------------------------------------------ .pfx files */
static int read_file_w(const char* path, BYTE** data, DWORD* len) {
  *data = NULL;
  *len = 0;
  wchar_t* w = to_wide(path);
  if (!w) return -1;
  HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  free(w);
  if (h == INVALID_HANDLE_VALUE) return -1;
  LARGE_INTEGER sz;
  int ok = GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 16 * 1024 * 1024;
  BYTE* p = ok ? (BYTE*)malloc((size_t)sz.QuadPart) : NULL;
  DWORD got = 0;
  ok = p && ReadFile(h, p, (DWORD)sz.QuadPart, &got, NULL) && got == (DWORD)sz.QuadPart;
  CloseHandle(h);
  if (!ok) {
    free(p);
    return -1;
  }
  *data = p;
  *len = got;
  return 0;
}

static HCERTSTORE open_my_store(void);

/* True when a certificate in the user's store uses this key container: then it is not ours
 * to delete (Wine gives every imported key the same container name). */
static int container_in_use(const CRYPT_KEY_PROV_INFO* ki) {
  HCERTSTORE my = open_my_store();
  int used = 0;
  PCCERT_CONTEXT c = NULL;
  while (my && !used && (c = CertEnumCertificatesInStore(my, c)) != NULL) {
    DWORD n = 0;
    if (!CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, NULL, &n) || !n) continue;
    CRYPT_KEY_PROV_INFO* o = (CRYPT_KEY_PROV_INFO*)malloc(n);
    if (o && CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, o, &n) && o->pwszContainerName &&
        ki->pwszContainerName && !wcscmp(o->pwszContainerName, ki->pwszContainerName))
      used = 1;
    free(o);
  }
  if (c) CertFreeCertificateContext(c);
  if (my) CertCloseStore(my, 0);
  return used;
}

/* Removes key containers that a persisting import left behind. */
static void delete_imported_keys(HCERTSTORE store) {
  PCCERT_CONTEXT c = NULL;
  while ((c = CertEnumCertificatesInStore(store, c)) != NULL) {
    DWORD n = 0;
    if (!CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, NULL, &n) || !n) continue;
    CRYPT_KEY_PROV_INFO* ki = (CRYPT_KEY_PROV_INFO*)malloc(n);
    if (ki && CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, ki, &n) && !container_in_use(ki)) {
      if (ki->dwProvType == 0) {
        NCRYPT_PROV_HANDLE prov = 0;
        NCRYPT_KEY_HANDLE key = 0;
        if (NCryptOpenStorageProvider(&prov, ki->pwszProvName, 0) == ERROR_SUCCESS) {
          if (NCryptOpenKey(prov, &key, ki->pwszContainerName, 0, ki->dwFlags & NCRYPT_MACHINE_KEY_FLAG) ==
              ERROR_SUCCESS)
            NCryptDeleteKey(key, 0); /* frees the handle */
          NCryptFreeObject(prov);
        }
      } else {
        HCRYPTPROV h = 0;
        CryptAcquireContextW(&h, ki->pwszContainerName, ki->pwszProvName, ki->dwProvType,
                             CRYPT_DELETEKEYSET | (ki->dwFlags & CRYPT_MACHINE_KEYSET));
      }
    }
    free(ki);
  }
}

/* Imports a .pfx into a memory store. Returns 0, 1 = wrong password, 2 = other error. */
static int import_pfx(const char* path, const char* password, int persist, HCERTSTORE* out, int* persisted,
                      char* err, int errLen) {
  *out = NULL;
  *persisted = 0;
  BYTE* der = NULL;
  DWORD len = 0;
  if (read_file_w(path, &der, &len)) {
    set_err(err, errLen, "cannot read the .pfx/.p12 file");
    return 2;
  }
  CRYPT_DATA_BLOB blob = {len, der};
  int ret = 2;
  wchar_t* pw = to_wide(password);
  if (!pw) {
    set_err(err, errLen, "out of memory");
  } else if (!PFXIsPFXBlob(&blob)) {
    set_err(err, errLen, "not a .pfx/.p12 file");
  } else {
    /* An empty password can mean "" or no password at all; try both. Keys stay in memory
     * (Windows 8+); older systems persist them, and we delete them after signing. */
    const wchar_t* tries[2] = {pw, NULL};
    int nTries = pw[0] ? 1 : 2;
    DWORD code = 0;
    HCERTSTORE s = NULL;
    for (int i = 0; i < nTries && !s; ++i) {
      if (!persist) s = PFXImportCertStore(&blob, tries[i], PKCS12_NO_PERSIST_KEY | PKCS12_ALWAYS_CNG_KSP);
      if (!s && !persist) s = PFXImportCertStore(&blob, tries[i], PKCS12_NO_PERSIST_KEY);
      if (!s) {
        code = GetLastError();
        if (code == ERROR_INVALID_PASSWORD) continue;
        s = PFXImportCertStore(&blob, tries[i], CRYPT_USER_KEYSET);
        *persisted = s != NULL;
        if (!s) code = GetLastError();
      }
    }
    if (s) {
      *out = s;
      ret = 0;
    } else if (code == ERROR_INVALID_PASSWORD) {
      set_err(err, errLen, "wrong password");
      ret = 1;
    } else if (code == 0) { /* Wine reports no reason */
      set_err(err, errLen, "wrong password, or the .pfx file cannot be read");
      ret = 1;
    } else {
      set_err_code(err, errLen, "cannot import the .pfx file", code);
    }
  }
  if (pw) {
    SecureZeroMemory(pw, wcslen(pw) * sizeof(wchar_t));
    free(pw);
  }
  SecureZeroMemory(der, len);
  free(der);
  return ret;
}

static PCCERT_CONTEXT find_cert_with_key(HCERTSTORE s) {
  PCCERT_CONTEXT c = NULL;
  while ((c = CertEnumCertificatesInStore(s, c)) != NULL) {
    DWORD n = 0;
    if (CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, NULL, &n) ||
        CertGetCertificateContextProperty(c, CERT_NCRYPT_KEY_HANDLE_PROP_ID, NULL, &n) ||
        CertGetCertificateContextProperty(c, CERT_KEY_CONTEXT_PROP_ID, NULL, &n))
      return c; /* ours now: the enumeration stops here */
  }
  return NULL;
}

/* Legacy CryptoAPI keys in a PROV_RSA_FULL provider cannot hash with SHA-256: open the same
 * key container through the AES provider instead. Returns 0 when the key is fine to use. */
static void fix_key_spec(HCRYPTPROV prov, DWORD* keySpec) {
  /* Wine records an invalid key spec for imported keys: use the one the container has. */
  HCRYPTKEY k = 0;
  if ((*keySpec == AT_SIGNATURE || *keySpec == AT_KEYEXCHANGE) && CryptGetUserKey(prov, *keySpec, &k)) {
    CryptDestroyKey(k);
    return;
  }
  for (DWORD sp = AT_KEYEXCHANGE; sp <= AT_SIGNATURE; ++sp)
    if (CryptGetUserKey(prov, sp, &k)) {
      CryptDestroyKey(k);
      *keySpec = sp;
      return;
    }
}

static int sha256_capable(PCCERT_CONTEXT cert, HCRYPTPROV_OR_NCRYPT_KEY_HANDLE* key, DWORD* keySpec, BOOL* freeKey) {
  if (*keySpec == CERT_NCRYPT_KEY_SPEC) return 0;
  fix_key_spec(*key, keySpec);
  DWORD type = 0, tl = sizeof type;
  if (!CryptGetProvParam(*key, PP_PROVTYPE, (BYTE*)&type, &tl, 0) || type != PROV_RSA_FULL) return 0;
  DWORD n = 0;
  int ret = -1;
  if (!CertGetCertificateContextProperty(cert, CERT_KEY_PROV_INFO_PROP_ID, NULL, &n) || !n) return -1;
  CRYPT_KEY_PROV_INFO* ki = (CRYPT_KEY_PROV_INFO*)malloc(n);
  HCRYPTPROV h = 0;
  if (ki && CertGetCertificateContextProperty(cert, CERT_KEY_PROV_INFO_PROP_ID, ki, &n) &&
      CryptAcquireContextW(&h, ki->pwszContainerName, MS_ENH_RSA_AES_PROV_W, PROV_RSA_AES,
                           (ki->dwFlags & CRYPT_MACHINE_KEYSET) | CRYPT_SILENT)) {
    if (*freeKey) CryptReleaseContext(*key, 0);
    *key = h;
    *freeKey = TRUE;
    fix_key_spec(h, keySpec);
    ret = 0;
  }
  free(ki);
  return ret;
}

/* ------------------------------------------------------------------ signing */
static int api_sign(const char* certId, const char* pfxPath, const char* password, const unsigned char* data,
                    size_t size, EpBuffer* cms, char* err, int errLen) {
  cms->data = NULL;
  cms->size = 0;
  if (size > 0xFFFFFFFFu) {
    set_err(err, errLen, "the document is too large to sign");
    return -1;
  }
  HCERTSTORE store = NULL;
  PCCERT_CONTEXT cert = NULL;
  int persisted = 0, fromPfx = 0, ret = -1;
  if (certId && *certId) {
    BYTE thumb[20];
    if (strlen(certId) != 40) {
      set_err(err, errLen, "certificate not found");
      return -1;
    }
    for (int i = 0; i < 40; ++i) {
      char ch = certId[i];
      int v = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
              : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
      if (v < 0) {
        set_err(err, errLen, "certificate not found");
        return -1;
      }
      thumb[i / 2] = (BYTE)(i % 2 ? (thumb[i / 2] << 4) | v : v);
    }
    store = open_my_store();
    CRYPT_HASH_BLOB hb = {20, thumb};
    if (store) cert = CertFindCertificateInStore(store, ENC, 0, CERT_FIND_SHA1_HASH, &hb, NULL);
    if (!cert) {
      set_err(err, errLen, "certificate not found");
      goto done;
    }
  } else if (pfxPath && *pfxPath) {
    fromPfx = 1;
    if (import_pfx(pfxPath, password, 0, &store, &persisted, err, errLen)) return -1;
    cert = find_cert_with_key(store);
    if (!cert) {
      set_err(err, errLen, "the .pfx file contains no private key");
      goto done;
    }
  } else {
    set_err(err, errLen, "no certificate given");
    return -1;
  }

  {
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE key = 0;
    DWORD keySpec = 0;
    BOOL freeKey = FALSE;
    /* Store certificates may need the Windows PIN prompt of a smart card: not silent. */
    DWORD flags = CRYPT_ACQUIRE_PREFER_NCRYPT_KEY_FLAG | (fromPfx ? CRYPT_ACQUIRE_SILENT_FLAG : 0);
    BOOL got = CryptAcquireCertificatePrivateKey(cert, flags, NULL, &key, &keySpec, &freeKey);
    DWORD code = got ? 0 : GetLastError();
    if (!got) { /* an in-memory key that the call does not pick up by itself (Wine) */
      CERT_KEY_CONTEXT kc;
      DWORD kl = sizeof kc;
      memset(&kc, 0, sizeof kc);
      if (CertGetCertificateContextProperty(cert, CERT_KEY_CONTEXT_PROP_ID, &kc, &kl) && kc.hCryptProv) {
        key = kc.hCryptProv;
        keySpec = kc.dwKeySpec;
        freeKey = FALSE;
        got = TRUE;
      }
    }
    if (got && sha256_capable(cert, &key, &keySpec, &freeKey) != 0) {
      if (freeKey) CryptReleaseContext(key, 0);
      key = 0;
      freeKey = FALSE;
      got = FALSE;
      code = (DWORD)NTE_BAD_ALGID;
    }
    if (!got && fromPfx && !persisted) {
      /* last resort: a temporary key container, deleted again below */
      CertFreeCertificateContext(cert);
      cert = NULL;
      CertCloseStore(store, 0);
      store = NULL;
      if (import_pfx(pfxPath, password, 1, &store, &persisted, err, errLen)) goto done;
      cert = find_cert_with_key(store);
      got = cert && CryptAcquireCertificatePrivateKey(cert, flags, NULL, &key, &keySpec, &freeKey);
      if (!got) code = GetLastError();
      if (got && sha256_capable(cert, &key, &keySpec, &freeKey) != 0) {
        if (freeKey) CryptReleaseContext(key, 0);
        freeKey = FALSE;
        got = FALSE;
        code = (DWORD)NTE_BAD_ALGID;
      }
    }
    if (!got) {
      set_err_code(err, errLen, "cannot use the private key of this certificate", code);
      goto done;
    }
    if (!fromPfx && password && *password) {
      if (keySpec == CERT_NCRYPT_KEY_SPEC) {
        wchar_t* pin = to_wide(password);
        if (pin) {
          NCryptSetProperty(key, NCRYPT_PIN_PROPERTY, (PBYTE)pin, (DWORD)((wcslen(pin) + 1) * sizeof(wchar_t)), 0);
          SecureZeroMemory(pin, wcslen(pin) * sizeof(wchar_t));
          free(pin);
        }
      } else {
        CryptSetProvParam(key, keySpec == AT_KEYEXCHANGE ? PP_KEYEXCHANGE_PIN : PP_SIGNATURE_PIN,
                          (const BYTE*)password, 0);
      }
    }

    /* Certificates to embed: the chain without its self-signed root. */
    CERT_BLOB certBlobs[10];
    DWORD nCerts = 0;
    PCCERT_CHAIN_CONTEXT chain = NULL;
    CERT_CHAIN_PARA para;
    memset(&para, 0, sizeof para);
    para.cbSize = sizeof para;
    if (CertGetCertificateChain(NULL, cert, NULL, store, &para, 0, NULL, &chain) && chain->cChain > 0) {
      PCERT_SIMPLE_CHAIN sc = chain->rgpChain[0];
      for (DWORD i = 0; i < sc->cElement && nCerts < 10; ++i) {
        PCERT_CHAIN_ELEMENT el = sc->rgpElement[i];
        if (i > 0 && (el->TrustStatus.dwInfoStatus & CERT_TRUST_IS_SELF_SIGNED)) break;
        certBlobs[nCerts].cbData = el->pCertContext->cbCertEncoded;
        certBlobs[nCerts].pbData = el->pCertContext->pbCertEncoded;
        ++nCerts;
      }
    }
    if (nCerts == 0) {
      certBlobs[0].cbData = cert->cbCertEncoded;
      certBlobs[0].pbData = cert->pbCertEncoded;
      nCerts = 1;
    }

    /* Signed attributes besides contentType + messageDigest (added by CryptMsg):
     * signingTime and ESS signing-certificate-v2 (what PAdES readers look for). */
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    BYTE timeEnc[32];
    DWORD timeLen = sizeof timeEnc;
    BYTE certHash[32];
    Buf scv2 = {0};
    CRYPT_ATTR_BLOB timeBlob, scBlob;
    CRYPT_ATTRIBUTE attrs[2];
    DWORD nAttrs = 0;
    if (CryptEncodeObject(ENC, szOID_RSA_signingTime, &now, timeEnc, &timeLen)) {
      timeBlob.cbData = timeLen;
      timeBlob.pbData = timeEnc;
      attrs[nAttrs].pszObjId = (LPSTR)szOID_RSA_signingTime;
      attrs[nAttrs].cValue = 1;
      attrs[nAttrs].rgValue = &timeBlob;
      ++nAttrs;
    }
    if (sha256(cert->pbCertEncoded, cert->cbCertEncoded, certHash)) {
      der_signing_cert_v2(&scv2, certHash);
      if (!scv2.oom) {
        scBlob.cbData = (DWORD)scv2.n;
        scBlob.pbData = scv2.p;
        attrs[nAttrs].pszObjId = (LPSTR)SIGNING_CERT_V2_OID;
        attrs[nAttrs].cValue = 1;
        attrs[nAttrs].rgValue = &scBlob;
        ++nAttrs;
      }
    }

    CMSG_SIGNER_ENCODE_INFO signer;
    memset(&signer, 0, sizeof signer);
    signer.cbSize = sizeof signer;
    signer.pCertInfo = cert->pCertInfo;
    signer.hCryptProv = key; /* hNCryptKey shares the union */
    signer.dwKeySpec = keySpec;
    signer.HashAlgorithm.pszObjId = (LPSTR)szOID_NIST_sha256;
    signer.cAuthAttr = nAttrs;
    signer.rgAuthAttr = attrs;
    CMSG_SIGNED_ENCODE_INFO info;
    memset(&info, 0, sizeof info);
    info.cbSize = sizeof info;
    info.cSigners = 1;
    info.rgSigners = &signer;
    info.cCertEncoded = nCerts;
    info.rgCertEncoded = certBlobs;

    HCRYPTMSG msg = CryptMsgOpenToEncode(ENC, CMSG_DETACHED_FLAG, CMSG_SIGNED, &info, NULL, NULL);
    DWORD outLen = 0;
    if (!msg) {
      set_err_code(err, errLen, "cannot start the signature", GetLastError());
    } else if (!CryptMsgUpdate(msg, data, (DWORD)size, TRUE)) {
      DWORD e = GetLastError();
      set_err_code(err, errLen,
                   e == ERROR_CANCELLED || e == (DWORD)SCARD_W_CANCELLED_BY_USER ? "signing was cancelled"
                   : e == (DWORD)SCARD_W_WRONG_CHV || e == (DWORD)NTE_BAD_KEY_STATE ? "wrong PIN"
                                                                                       : "signing with the private key failed",
                   e);
    } else if (!CryptMsgGetParam(msg, CMSG_CONTENT_PARAM, 0, NULL, &outLen) || !outLen) {
      set_err_code(err, errLen, "cannot read the signature", GetLastError());
    } else {
      cms->data = (unsigned char*)malloc(outLen);
      if (cms->data && CryptMsgGetParam(msg, CMSG_CONTENT_PARAM, 0, cms->data, &outLen)) {
        cms->size = outLen;
        ret = 0;
      } else {
        free(cms->data);
        cms->data = NULL;
        set_err(err, errLen, "out of memory");
      }
    }
    if (msg) CryptMsgClose(msg);
    buf_free(&scv2);
    if (chain) CertFreeCertificateChain(chain);
    if (freeKey) {
      if (keySpec == CERT_NCRYPT_KEY_SPEC)
        NCryptFreeObject(key);
      else
        CryptReleaseContext(key, 0);
    }
  }

done:
  if (cert) CertFreeCertificateContext(cert);
  if (store) {
    if (persisted) delete_imported_keys(store);
    CertCloseStore(store, 0);
  }
  return ret;
}

/* ------------------------------------------------------------------ verification */
/* Extra trusted roots for tests: EASYPDF_SIGN_TRUST names a PEM (or DER) file. A chain whose
 * only fault is an untrusted root counts as trusted when that root is in the file. */
static HCERTSTORE g_extraRoots;
static int g_extraLoaded;

static HCERTSTORE extra_roots(void) {
  if (g_extraLoaded) return g_extraRoots;
  g_extraLoaded = 1;
  const char* path = getenv("EASYPDF_SIGN_TRUST");
  if (!path || !*path) return NULL;
  BYTE* data = NULL;
  DWORD len = 0;
  if (read_file_w(path, &data, &len)) return NULL;
  HCERTSTORE s = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
  if (s) {
    const char* p = (const char*)data;
    const char* end = p + len;
    int any = 0;
    static const char kBegin[] = "-----BEGIN CERTIFICATE-----", kEnd[] = "-----END CERTIFICATE-----";
    for (;;) {
      const char* b = NULL;
      for (const char* q = p; q + sizeof kBegin - 1 <= end; ++q)
        if (memcmp(q, kBegin, sizeof kBegin - 1) == 0) {
          b = q;
          break;
        }
      if (!b) break;
      const char* e = NULL;
      for (const char* q = b; q + sizeof kEnd - 1 <= end; ++q)
        if (memcmp(q, kEnd, sizeof kEnd - 1) == 0) {
          e = q + sizeof kEnd - 1;
          break;
        }
      if (!e) break;
      BYTE der[8192];
      DWORD dl = sizeof der;
      if (CryptStringToBinaryA(b, (DWORD)(e - b), CRYPT_STRING_BASE64HEADER, der, &dl, NULL, NULL))
        any |= CertAddEncodedCertificateToStore(s, X509_ASN_ENCODING, der, dl, CERT_STORE_ADD_ALWAYS, NULL);
      p = e;
    }
    if (!any) CertAddEncodedCertificateToStore(s, X509_ASN_ENCODING, data, len, CERT_STORE_ADD_ALWAYS, NULL);
  }
  free(data);
  g_extraRoots = s;
  return s;
}

static int in_extra_roots(PCCERT_CONTEXT root) {
  HCERTSTORE s = extra_roots();
  if (!s) return 0;
  PCCERT_CONTEXT c = CertFindCertificateInStore(s, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, root, NULL);
  if (c) CertFreeCertificateContext(c);
  return c != NULL;
}

static void signing_time(HCRYPTMSG msg, EpVerifyInfo* info) {
  DWORD n = 0;
  if (!CryptMsgGetParam(msg, CMSG_SIGNER_AUTH_ATTR_PARAM, 0, NULL, &n) || !n) return;
  CRYPT_ATTRIBUTES* a = (CRYPT_ATTRIBUTES*)malloc(n);
  if (a && CryptMsgGetParam(msg, CMSG_SIGNER_AUTH_ATTR_PARAM, 0, a, &n)) {
    for (DWORD i = 0; i < a->cAttr; ++i) {
      if (strcmp(a->rgAttr[i].pszObjId, szOID_RSA_signingTime) || a->rgAttr[i].cValue < 1) continue;
      FILETIME ft;
      DWORD fl = sizeof ft;
      if (CryptDecodeObject(ENC, szOID_RSA_signingTime, a->rgAttr[i].rgValue[0].pbData,
                            a->rgAttr[i].rgValue[0].cbData, 0, &ft, &fl))
        file_time_iso(&ft, info->signingTime, sizeof info->signingTime);
      break;
    }
  }
  free(a);
}

/* Compares the signed messageDigest attribute with our own hash of the data. Windows does
 * this inside CMSG_CTRL_VERIFY_SIGNATURE, Wine does not; doing it here makes both agree.
 * Returns 1 match, 0 mismatch, -1 no such attribute / unknown algorithm. */
static int digest_matches(HCRYPTMSG msg, const unsigned char* data, size_t size) {
  int ret = -1;
  DWORD n = 0;
  CMSG_SIGNER_INFO* si = NULL;
  CRYPT_DATA_BLOB* md = NULL;
  if (!CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, NULL, &n) || !n) return -1;
  si = (CMSG_SIGNER_INFO*)malloc(n);
  if (!si || !CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, si, &n)) goto out;
  const char* oid = si->HashAlgorithm.pszObjId;
  LPCWSTR alg = !oid ? NULL
                : !strcmp(oid, szOID_NIST_sha256) ? BCRYPT_SHA256_ALGORITHM
                : !strcmp(oid, szOID_NIST_sha384) ? BCRYPT_SHA384_ALGORITHM
                : !strcmp(oid, szOID_NIST_sha512) ? BCRYPT_SHA512_ALGORITHM
                : !strcmp(oid, szOID_OIWSEC_sha1) ? BCRYPT_SHA1_ALGORITHM
                                                  : NULL;
  if (!alg) goto out;
  for (DWORD i = 0; i < si->AuthAttrs.cAttr; ++i) {
    CRYPT_ATTRIBUTE* at = &si->AuthAttrs.rgAttr[i];
    if (strcmp(at->pszObjId, szOID_PKCS_9_MESSAGE_DIGEST) || at->cValue < 1) continue;
    DWORD ml = 0;
    if (!CryptDecodeObject(ENC, X509_OCTET_STRING, at->rgValue[0].pbData, at->rgValue[0].cbData, 0, NULL, &ml))
      break;
    md = (CRYPT_DATA_BLOB*)malloc(ml);
    if (!md || !CryptDecodeObject(ENC, X509_OCTET_STRING, at->rgValue[0].pbData, at->rgValue[0].cbData, 0, md, &ml))
      break;
    BYTE h[64];
    DWORD hl = sizeof h;
    if (!CryptHashCertificate2(alg, 0, NULL, data, (DWORD)size, h, &hl)) break;
    ret = md->cbData == hl && memcmp(md->pbData, h, hl) == 0;
    break;
  }
out:
  free(md);
  free(si);
  return ret;
}

#define VFAIL(m)                                                       \
  do {                                                                 \
    snprintf(info->message, sizeof info->message, "%s", (m));          \
    goto out;                                                          \
  } while (0)

static int api_verify(const unsigned char* cms, size_t cmsSize, const unsigned char* data, size_t size,
                      EpVerifyInfo* info) {
  memset(info, 0, sizeof *info);
  if (cmsSize > 0xFFFFFFFFu || size > 0xFFFFFFFFu) {
    snprintf(info->message, sizeof info->message, "the signature data (CMS) cannot be read");
    return -1;
  }
  int ret = 0;
  HCRYPTMSG msg = NULL;
  HCERTSTORE msgStore = NULL;
  PCCERT_CONTEXT signer = NULL;
  PCCERT_CHAIN_CONTEXT chain = NULL;
  CERT_INFO* ci = NULL;
  BYTE* content = NULL;

  /* adbe.pkcs7.sha1 embeds a SHA-1 digest of the data; adbe.pkcs7.detached embeds nothing. */
  msg = CryptMsgOpenToDecode(ENC, 0, 0, 0, NULL, NULL);
  if (!msg || !CryptMsgUpdate(msg, cms, (DWORD)cmsSize, TRUE)) {
    ret = -1;
    snprintf(info->message, sizeof info->message, "the signature data (CMS) cannot be read");
    goto out;
  }
  DWORD type = 0, tl = sizeof type, contentLen = 0;
  if (!CryptMsgGetParam(msg, CMSG_TYPE_PARAM, 0, &type, &tl) || type != CMSG_SIGNED) {
    ret = -1;
    snprintf(info->message, sizeof info->message, "the signature data (CMS) cannot be read");
    goto out;
  }
  CryptMsgGetParam(msg, CMSG_CONTENT_PARAM, 0, NULL, &contentLen);
  if (contentLen > 0) {
    content = (BYTE*)malloc(contentLen);
    if (!content || !CryptMsgGetParam(msg, CMSG_CONTENT_PARAM, 0, content, &contentLen)) VFAIL("out of memory");
    BYTE s1[20];
    DWORD sl = sizeof s1;
    if (!CryptHashCertificate2(BCRYPT_SHA1_ALGORITHM, 0, NULL, data, (DWORD)size, s1, &sl)) VFAIL("hashing failed");
    const BYTE* d = content;
    DWORD dl = contentLen;
    if (dl == 22 && d[0] == 0x04 && d[1] == 20) d += 2, dl -= 2;
    if (dl != 20 || memcmp(d, s1, 20)) VFAIL("the document digest does not match");
  } else {
    CryptMsgClose(msg);
    msg = CryptMsgOpenToDecode(ENC, CMSG_DETACHED_FLAG, 0, 0, NULL, NULL);
    if (!msg || !CryptMsgUpdate(msg, cms, (DWORD)cmsSize, TRUE)) {
      ret = -1;
      snprintf(info->message, sizeof info->message, "the signature data (CMS) cannot be read");
      goto out;
    }
    if (!CryptMsgUpdate(msg, data, (DWORD)size, TRUE)) VFAIL("the signed data cannot be processed");
  }

  DWORD n = 0;
  if (!CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, NULL, &n) || !n) VFAIL("the signature has no signer");
  ci = (CERT_INFO*)malloc(n);
  if (!ci || !CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, ci, &n)) VFAIL("the signature has no signer");
  msgStore = CertOpenStore(CERT_STORE_PROV_MSG, ENC, 0, 0, msg);
  if (msgStore) signer = CertGetSubjectCertificateFromStore(msgStore, ENC, ci);
  if (!signer) VFAIL("the signature does not contain the signer's certificate");
  {
    char* subj = name_string(&signer->pCertInfo->Subject);
    set_err(info->signer, sizeof info->signer, subj);
    free(subj);
  }
  signing_time(msg, info);
  info->certExpired = CertVerifyTimeValidity(NULL, signer->pCertInfo) != 0;

  if (contentLen == 0 && digest_matches(msg, data, size) == 0)
    VFAIL("the document was changed after it was signed (digest mismatch)");

  CMSG_CTRL_VERIFY_SIGNATURE_EX_PARA vp;
  memset(&vp, 0, sizeof vp);
  vp.cbSize = sizeof vp;
  vp.dwSignerIndex = 0;
  vp.dwSignerType = CMSG_VERIFY_SIGNER_CERT;
  vp.pvSigner = (void*)signer;
  if (!CryptMsgControl(msg, 0, CMSG_CTRL_VERIFY_SIGNATURE_EX, &vp)) {
    DWORD e = GetLastError();
    if (e == (DWORD)CRYPT_E_HASH_VALUE)
      VFAIL("the document was changed after it was signed (digest mismatch)");
    if (e == (DWORD)NTE_BAD_SIGNATURE || e == (DWORD)NTE_BAD_DATA)
      VFAIL("the signature does not match the signer's certificate");
    if (e == (DWORD)NTE_BAD_ALGID || e == (DWORD)CRYPT_E_UNKNOWN_ALGO || e == (DWORD)NTE_NOT_SUPPORTED) {
      snprintf(info->message, sizeof info->message, "unsupported signature algorithm (error 0x%08lx)",
               (unsigned long)e);
      goto out;
    }
    snprintf(info->message, sizeof info->message, "the signature does not match (error 0x%08lx)", (unsigned long)e);
    goto out;
  }
  info->signatureValid = 1;

  /* Trust: the Windows chain engine (offline, no revocation check: fast and private). */
  {
    CERT_CHAIN_PARA para;
    memset(&para, 0, sizeof para);
    para.cbSize = sizeof para;
    if (CertGetCertificateChain(NULL, signer, NULL, msgStore, &para, 0, NULL, &chain) && chain->cChain > 0) {
      DWORD errs = chain->TrustStatus.dwErrorStatus;
      errs &= ~(DWORD)(CERT_TRUST_IS_NOT_TIME_VALID | CERT_TRUST_IS_NOT_TIME_NESTED | CERT_TRUST_REVOCATION_STATUS_UNKNOWN |
                       CERT_TRUST_IS_OFFLINE_REVOCATION | CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
      if (errs & (CERT_TRUST_IS_UNTRUSTED_ROOT | CERT_TRUST_IS_PARTIAL_CHAIN)) {
        /* a test root from EASYPDF_SIGN_TRUST: the last element, or the issuer of a partial chain */
        PCERT_SIMPLE_CHAIN sc = chain->rgpChain[0];
        PCCERT_CONTEXT last = sc->cElement ? sc->rgpElement[sc->cElement - 1]->pCertContext : NULL;
        int known = 0;
        if (last && (errs & CERT_TRUST_IS_UNTRUSTED_ROOT)) known = in_extra_roots(last);
        if (last && !known && (errs & CERT_TRUST_IS_PARTIAL_CHAIN)) {
          HCERTSTORE s = extra_roots();
          PCCERT_CONTEXT issuer = NULL;
          DWORD f = CERT_STORE_SIGNATURE_FLAG;
          if (s) issuer = CertGetIssuerCertificateFromStore(s, last, NULL, &f);
          known = issuer && f == 0;
          if (issuer) CertFreeCertificateContext(issuer);
        }
        if (known) errs &= ~(DWORD)(CERT_TRUST_IS_UNTRUSTED_ROOT | CERT_TRUST_IS_PARTIAL_CHAIN);
      }
      info->certTrusted = errs == 0;
      if (!info->certTrusted)
        snprintf(info->message, sizeof info->message, "%s",
                 (errs & (CERT_TRUST_IS_UNTRUSTED_ROOT | CERT_TRUST_IS_PARTIAL_CHAIN))
                     ? "the signer's certificate is not from a trusted authority"
                 : (errs & CERT_TRUST_IS_REVOKED) ? "the signer's certificate was revoked"
                                                  : "the signer's certificate chain is not valid");
      else if (info->certExpired)
        snprintf(info->message, sizeof info->message, "the signer's certificate has expired or is not yet valid");
    } else {
      snprintf(info->message, sizeof info->message, "the signer's certificate chain cannot be built");
    }
  }

out:
  if (chain) CertFreeCertificateChain(chain);
  if (signer) CertFreeCertificateContext(signer);
  if (msgStore) CertCloseStore(msgStore, 0);
  free(ci);
  free(content);
  if (msg) CryptMsgClose(msg);
  return ret;
}

static void api_free_buffer(EpBuffer* b) {
  if (!b) return;
  free(b->data);
  b->data = NULL;
  b->size = 0;
}

static const EpSignApi kApi = {api_list, api_free_certs, api_sign, api_verify, api_free_buffer};
static const EpPlugin kPlugin = {EP_ABI_VERSION, EP_KIND_SIGN, "sign", "Digital signatures", "1.0",
                                 "none (Windows CryptoAPI)", &kApi};

EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  (void)host;
  return &kPlugin;
}
