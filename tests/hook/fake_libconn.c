// fake_libconn.c - a stand-in for BMW's libconn_carplay.so on Linux, for testing libcpmap.so (the hook) without the car.
// Same exported names and call shapes as the car's library (from our Ghidra analysis); a tiny CF implementation; real
// sockets; crypto via OpenSSL. Built as libconn_carplay.so; the hook is LD_PRELOADed in front of it, as in Connectivity.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <openssl/evp.h>

typedef void *CFT;
enum { T_STR = 1, T_NUM, T_ARR, T_DICT };
typedef struct Obj { int type, rc; char *s; long long n; struct Obj **k, **v; int cnt, cap; const void *cb1, *cb2; } Obj;

// the callback "tables": the hook must pass exactly these
const int kCFLDictionaryKeyCallBacksCFLTypes = 1, kCFLDictionaryValueCallBacksCFLTypes = 2, kCFLArrayCallBacksCFLTypes = 3;
int fake_bad_callbacks;  // counts objects created with the wrong callbacks

static Obj *mk(int t) { Obj *o = calloc(1, sizeof *o); o->type = t; o->rc = 1; return o; }
CFT CFRetain(CFT x) { if (x) ((Obj *)x)->rc++; return x; }
void CFRelease(CFT x) {
  Obj *o = x;
  if (!o || --o->rc) return;
  for (int i = 0; i < o->cnt; i++) { if (o->k) CFRelease(o->k[i]); if (o->v) CFRelease(o->v[i]); }
  free(o->k); free(o->v); free(o->s); free(o);
}
unsigned CFGetTypeID(CFT x) { return ((Obj *)x)->type; }
unsigned CFStringGetTypeID(void) { return T_STR; }
unsigned CFArrayGetTypeID(void) { return T_ARR; }
unsigned CFDictionaryGetTypeID(void) { return T_DICT; }
CFT CFStringCreateWithCString(void *a, const char *s, uint32_t enc) { (void)a; Obj *o = mk(T_STR); o->s = strdup(s); if (enc != 0x08000100u) fake_bad_callbacks++; return o; }
static CFT num(long long n) { Obj *o = mk(T_NUM); o->n = n; return o; }
int CFEqual(CFT a, CFT b) {
  Obj *x = a, *y = b;
  if (x == y) return 1;
  if (!x || !y || x->type != y->type) return 0;
  if (x->type == T_STR) return !strcmp(x->s, y->s);
  if (x->type == T_NUM) return x->n == y->n;
  return 0;
}
int CFStringGetCString(CFT s, char *b, int cap, uint32_t enc) { (void)enc; snprintf(b, cap, "%s", ((Obj *)s)->s); return 1; }
static void grow(Obj *o) { if (o->cnt == o->cap) { o->cap = o->cap ? o->cap * 2 : 8; o->k = realloc(o->k, o->cap * sizeof *o->k); o->v = realloc(o->v, o->cap * sizeof *o->v); } }
CFT CFArrayCreateMutable(void *a, int c, const void *cb) { (void)a; (void)c; Obj *o = mk(T_ARR); o->cb1 = cb; if (cb != &kCFLArrayCallBacksCFLTypes) fake_bad_callbacks++; return o; }
void CFArrayAppendValue(CFT a, CFT v) { Obj *o = a; grow(o); o->k[o->cnt] = 0; o->v[o->cnt++] = CFRetain(v); }
int CFArrayGetCount(CFT a) { return ((Obj *)a)->cnt; }
CFT CFArrayGetValueAtIndex(CFT a, int i) { return ((Obj *)a)->v[i]; }
CFT CFArrayCreateMutableCopy(void *a, int c, CFT src) { CFT n = CFArrayCreateMutable(a, c, ((Obj *)src)->cb1); for (int i = 0; i < CFArrayGetCount(src); i++) CFArrayAppendValue(n, CFArrayGetValueAtIndex(src, i)); return n; }
CFT CFDictionaryCreateMutable(void *a, int c, const void *kcb, const void *vcb) {
  (void)a; (void)c; Obj *o = mk(T_DICT); o->cb1 = kcb; o->cb2 = vcb;
  if (kcb != &kCFLDictionaryKeyCallBacksCFLTypes || vcb != &kCFLDictionaryValueCallBacksCFLTypes) fake_bad_callbacks++;
  return o;
}
static int find(Obj *d, CFT k) { for (int i = 0; i < d->cnt; i++) if (CFEqual(d->k[i], k)) return i; return -1; }
CFT CFDictionaryGetValue(CFT d, CFT k) { int i = find(d, k); return i < 0 ? 0 : ((Obj *)d)->v[i]; }
void CFDictionarySetValue(CFT d, CFT k, CFT v) {
  Obj *o = d; int i = find(o, k);
  CFRetain(v);
  if (i >= 0) { CFRelease(o->v[i]); o->v[i] = v; return; }
  grow(o); o->k[o->cnt] = CFRetain(k); o->v[o->cnt++] = v;
}
void CFDictionaryRemoveValue(CFT d, CFT k) {
  Obj *o = d; int i = find(o, k);
  if (i < 0) return;
  CFRelease(o->k[i]); CFRelease(o->v[i]);
  memmove(o->k + i, o->k + i + 1, (o->cnt - i - 1) * sizeof *o->k); memmove(o->v + i, o->v + i + 1, (o->cnt - i - 1) * sizeof *o->v);
  o->cnt--;
}
CFT CFDictionaryCreateMutableCopy(void *a, int c, CFT src) {
  Obj *s = src; CFT n = CFDictionaryCreateMutable(a, c, s->cb1, s->cb2);
  for (int i = 0; i < s->cnt; i++) CFDictionarySetValue(n, s->k[i], s->v[i]);
  return n;
}
void CFDictionarySetInt64(CFT d, CFT k, long long v) { CFT n = num(v); CFDictionarySetValue(d, k, n); CFRelease(n); }
long long CFDictionaryGetInt64(CFT d, CFT k, int *err) {
  Obj *v = CFDictionaryGetValue(d, k);
  if (!v || v->type != T_NUM) { if (err) *err = -6727; return 0; }
  if (err) *err = 0;
  return v->n;
}

// ---- the AirPlay side ------------------------------------------------------------------------------------------------------
static FILE *events(void) { static FILE *f; if (!f) f = fopen(getenv("FAKE_EVENTS") ? getenv("FAKE_EVENTS") : "/tmp/fake_events.txt", "w"); return f; }
static void ev(const char *fmt, const char *s, long long n) { fprintf(events(), fmt, s, n); fputc('\n', events()); fflush(events()); }
static CFT S(const char *s) { return CFStringCreateWithCString(0, s, 0x08000100u); }
static void dset(CFT d, const char *k, CFT v) { CFT ks = S(k); CFDictionarySetValue(d, ks, v); CFRelease(ks); CFRelease(v); }
static CFT newd(void) { return CFDictionaryCreateMutable(0, 0, &kCFLDictionaryKeyCallBacksCFLTypes, &kCFLDictionaryValueCallBacksCFLTypes); }
static CFT newa(void) { return CFArrayCreateMutable(0, 0, &kCFLArrayCallBacksCFLTypes); }

// BMW's firewall callbacks; the library uses their ADDRESS (through the GOT), so a preloaded definition receives the calls
void _Z21_handleServerOpenPortPvii(void *ctx, int port, int type) { (void)ctx; ev("fw_open_original %s%lld", "", (long long)port * 10 + type); }
void _Z22_handleServerClosePortPvii(void *ctx, int port, int type) { (void)ctx; ev("fw_close_original %s%lld", "", (long long)port * 10 + type); }
static void (*volatile g_open_cb)(void *, int, int) = _Z21_handleServerOpenPortPvii;
static void (*volatile g_close_cb)(void *, int, int) = _Z22_handleServerClosePortPvii;
static int g_fw_ctx_dummy;

CFT AirPlayCopyServerInfo(void *session, void *a2, void *a3, int *err) {
  (void)a2; (void)a3;
  CFT info = newd(), ext = newa(), disp = newa(), main = newd();
  CFT x = S("enhancedRequestCarUI"); CFArrayAppendValue(ext, x); CFRelease(x);
  dset(info, "extendedFeatures", ext);
  dset(info, "sourceVersion", S("280.33.8"));
  if (session) {
    dset(main, "uuid", S("e5f7a68d-7b0f-4305-984b-974f677a150b"));
    dset(main, "widthPixels", num(1440)); dset(main, "heightPixels", num(540)); dset(main, "maxFPS", num(30));
    dset(main, "features", num(2)); dset(main, "edid", S("EDID"));
    CFArrayAppendValue(disp, main);
    dset(info, "displays", disp);
  } else { CFRelease(disp); }
  CFRelease(main);
  if (err) *err = 0;
  return info;
}

int ServerSocketOpen(int family, int type, int proto, int port, int *outPort, int rcv, int *outSock) {
  (void)family; (void)type; (void)proto; (void)rcv;
  int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(0x7f000001); a.sin_port = htons(port < 0 ? -port + 40000 : port);
  if (bind(s, (void *)&a, sizeof a)) { a.sin_port = 0; if (bind(s, (void *)&a, sizeof a)) return -1; }
  listen(s, 1);
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);  // as the car's ServerSocketOpen (found in visit 2)
  socklen_t l = sizeof a; getsockname(s, (void *)&a, &l);
  *outPort = ntohs(a.sin_port); *outSock = s;
  return 0;
}

int AirPlayReceiverSessionSetup(void *session, CFT request, CFT *out) {
  (void)session;
  CFT resp = newd();
  CFT ks = S("streams"); CFT streams = CFDictionaryGetValue(request, ks); CFRelease(ks);
  if (streams) {
    CFT rs = newa();
    for (int i = 0; i < CFArrayGetCount(streams); i++) {
      CFT s = CFArrayGetValueAtIndex(streams, i);
      CFT kt = S("type"); long long t = CFDictionaryGetInt64(s, kt, 0); CFRelease(kt);
      if (t == 110) {  // the main screen, as BMW's code: data port + firewall
        CFT d = newd(); dset(d, "type", num(110)); dset(d, "dataPort", num(6030)); CFArrayAppendValue(rs, d); CFRelease(d);
        g_open_cb(&g_fw_ctx_dummy, 6030, 7);
      } else if (t != 111) {
        ev("unsupported stream type %s%lld", "", t);
      } else {
        ev("type 111 skipped by BMW code %s%lld", "", t);  // the real library skips it too
      }
    }
    dset(resp, "streams", rs);
  }
  ev("SETUP done by BMW code %s%lld", "", 0);
  *out = resp;
  return 0;
}
void AirPlayReceiverSessionTearDown(void *session, CFT request, int reason, void *flag) { (void)session; (void)request; (void)flag; ev("TEARDOWN by BMW code %s%lld", "", reason); g_close_cb(&g_fw_ctx_dummy, 6030, 7); }
int AirPlayReceiverSessionPlatformControl(void *s, uint32_t f, CFT cmd, CFT q, CFT p, CFT *r) { (void)s; (void)f; (void)q; (void)p; (void)r; ev("BMW PlatformControl %s%lld", ((Obj *)cmd)->s, 0); return -6714; }
int AirPlayReceiverSessionSendCommand(void *s, CFT cmd, void *c, void *x) {
  (void)s; (void)c; (void)x;
  CFT k = S("type"); Obj *t = CFDictionaryGetValue(cmd, k); CFRelease(k);
  ev("command to iPhone: %s%lld", t ? t->s : "?", 0);
  return 0;
}
// deterministic stand-ins for the key derivations (the test's fake iPhone computes the same)
int AirPlay_DeriveAESKeySHA512ForScreen(const uint8_t *mk, size_t len, uint32_t lo, uint32_t hi, uint8_t *key, uint8_t *iv) {
  for (int i = 0; i < 16; i++) { key[i] = mk[i % len] ^ (uint8_t)(lo >> (8 * (i & 3))); iv[i] = (uint8_t)(i * 7) ^ (uint8_t)hi; }
  return 0;
}
int PairingSessionDeriveKey(void *p, const char *salt, size_t sl, const char *info, size_t il, size_t kl, uint8_t *out) {
  (void)p; ev("PairingSessionDeriveKey salt=%s%lld", salt, (long long)sl);
  for (size_t i = 0; i < kl; i++) out[i] = (uint8_t)salt[i % sl] ^ (uint8_t)info[i % il] ^ (uint8_t)i;
  return 0;
}
int AES_CTR_Init(void *ctx, const uint8_t *k, const uint8_t *n) { EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new(); *(EVP_CIPHER_CTX **)ctx = c; return EVP_EncryptInit_ex(c, EVP_aes_128_ctr(), 0, k, n) == 1 ? 0 : -1; }
int AES_CTR_Update(void *ctx, const void *s, size_t n, void *d) { int o; return EVP_EncryptUpdate(*(EVP_CIPHER_CTX **)ctx, d, &o, s, (int)n) == 1 ? 0 : -1; }
void AES_CTR_Final(void *ctx) { EVP_CIPHER_CTX_free(*(EVP_CIPHER_CTX **)ctx); }
typedef struct { EVP_CIPHER_CTX *c; } ChaCtx;
void chacha20_poly1305_init_64x64(void *ctx, const uint8_t *key, const uint8_t *nonce) {
  ChaCtx *x = ctx; uint8_t iv[12] = {0}; memcpy(iv + 4, nonce, 8);
  x->c = EVP_CIPHER_CTX_new();
  EVP_DecryptInit_ex(x->c, EVP_chacha20_poly1305(), 0, 0, 0);
  EVP_CIPHER_CTX_ctrl(x->c, EVP_CTRL_AEAD_SET_IVLEN, 12, 0);
  EVP_DecryptInit_ex(x->c, 0, 0, key, iv);
}
void chacha20_poly1305_add_aad(void *ctx, const void *aad, size_t n) { int o; EVP_DecryptUpdate(((ChaCtx *)ctx)->c, 0, &o, aad, (int)n); }
size_t chacha20_poly1305_decrypt(void *ctx, const void *s, size_t n, void *d) { int o = 0; EVP_DecryptUpdate(((ChaCtx *)ctx)->c, d, &o, s, (int)n); return (size_t)o; }
size_t chacha20_poly1305_verify(void *ctx, void *d, const void *tag, int *err) {
  ChaCtx *x = ctx; int o = 0;
  EVP_CIPHER_CTX_ctrl(x->c, EVP_CTRL_AEAD_SET_TAG, 16, (void *)tag);
  *err = EVP_DecryptFinal_ex(x->c, d, &o) == 1 ? 0 : -6754;
  EVP_CIPHER_CTX_free(x->c);
  return (size_t)o;
}
