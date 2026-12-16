/* PKCS#11 tokens for the Mbed TLS backend: placeholder until implemented. */
#include <stdlib.h>

#include "sign_mbed.h"

void ep_p11_set_host(const EpHost* host) { (void)host; }

int ep_p11_list(EpCert** certs, int* count, char* err, int errLen) {
  (void)err;
  (void)errLen;
  *certs = NULL;
  *count = 0;
  return 0;
}

int ep_p11_sign(const char* certId, const char* pin, const unsigned char* data, size_t size, EpBuffer* cms,
                char* err, int errLen) {
  (void)certId; (void)pin; (void)data; (void)size; (void)cms;
  set_err(err, errLen, "certificate not found");
  return -1;
}
