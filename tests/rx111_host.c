// Host harness for rx111. OpenSSL stands in for BMW's AES_CTR_* and chacha20_poly1305_* exports.
// Usage: rx111_host <aes|chacha> <port> <key hex32|hex64> <iv hex32>
#include "rx111.h"
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int ctr_init(void *ctx, const uint8_t k[16], const uint8_t n[16]) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  *(EVP_CIPHER_CTX **)ctx = c;
  return EVP_EncryptInit_ex(c, EVP_aes_128_ctr(), 0, k, n) == 1 ? 0 : -1;
}
static int ctr_update(void *ctx, const void *s, size_t n, void *d) {
  int out = 0;
  return EVP_EncryptUpdate(*(EVP_CIPHER_CTX **)ctx, d, &out, s, (int)n) == 1 ? 0 : -1;
}
static void ctr_final(void *ctx) { EVP_CIPHER_CTX_free(*(EVP_CIPHER_CTX **)ctx); }
// RFC 7539 AEAD with the 64-bit nonce placed after 4 zero bytes (identical keystream to the 64x64 variant)
static long chacha_open(const uint8_t key[32], const uint8_t nonce8[8], const uint8_t *aad, size_t aad_len, uint8_t *buf,
                        size_t len) {
  uint8_t iv[12] = {0};
  memcpy(iv + 4, nonce8, 8);
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  int out = 0, ok = EVP_DecryptInit_ex(c, EVP_chacha20_poly1305(), 0, 0, 0) == 1 &&
                    EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_IVLEN, 12, 0) == 1 &&
                    EVP_DecryptInit_ex(c, 0, 0, key, iv) == 1 && EVP_DecryptUpdate(c, 0, &out, aad, (int)aad_len) == 1 &&
                    EVP_DecryptUpdate(c, buf, &out, buf, (int)(len - 16)) == 1 &&
                    EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_TAG, 16, buf + len - 16) == 1;
  int fin = 0;
  ok = ok && EVP_DecryptFinal_ex(c, buf + out, &fin) == 1;
  EVP_CIPHER_CTX_free(c);
  return ok ? (long)(len - 16) : -1;
}
static uint32_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
static void lg(const char *l) { printf("%s\n", l); fflush(stdout); }
static void hex(const char *s, uint8_t *o, int n) { for (int i = 0; i < n; i++) sscanf(s + 2 * i, "%2hhx", &o[i]); }

int main(int argc, char **argv) {
  if (argc != 5) return 2;
  rx111_keys keys;
  memset(&keys, 0, sizeof keys);
  keys.chacha = !strcmp(argv[1], "chacha");
  hex(argv[3], keys.key, keys.chacha ? 32 : 16);
  hex(argv[4], keys.iv, 16);
  int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)atoi(argv[2]));
  a.sin_addr.s_addr = htonl(0x7f000001);
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 1)) { perror("bind"); return 2; }
  printf("READY\n");
  fflush(stdout);
  int fd = accept(s, 0, 0);
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);  // as the car: the accepted socket is non-blocking (visit 2)
  rx111_env env = {ctr_init, ctr_update, ctr_final, chacha_open, lg, now_ms};
  rx111_player p = {-1, 0, 0};
  rx111_stats st;
  int rc = rx111_run(fd, &keys, &env, rx111_player_sink, &p, 0, &st);
  rx111_player_close(&p);
  printf("RESULT rc=%d records=%u frames=%u idr=%u configs=%u ignored=%u packets=%u player_failures=%u auth_failures=%u\n", rc,
         st.records, st.frames, st.idr, st.configs, st.ignored, st.player_packets, st.player_failures, st.auth_failures);
  return rc ? 1 : 0;
}
