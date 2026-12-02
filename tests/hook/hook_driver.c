// hook_driver.c - plays Connectivity's part: calls the AirPlay entry points of (fake) libconn_carplay.so as BMW's code does.
// libcpmap.so is LD_PRELOADed, so the calls reach the hook first, exactly as in the car.
// Usage: hook_driver <aes|chacha>    (stdin: a line "done" once the fake iPhone has finished streaming)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <dlfcn.h>
typedef void *CFT;
CFT AirPlayCopyServerInfo(void *, void *, void *, int *);
int AirPlayReceiverSessionSetup(void *, CFT, CFT *);
void AirPlayReceiverSessionTearDown(void *, CFT, int, void *);
int AirPlayReceiverSessionPlatformControl(void *, uint32_t, CFT, CFT, CFT, CFT *);
CFT CFStringCreateWithCString(void *, const char *, uint32_t);
CFT CFDictionaryCreateMutable(void *, int, const void *, const void *);
CFT CFArrayCreateMutable(void *, int, const void *);
void CFArrayAppendValue(CFT, CFT);
int CFArrayGetCount(CFT);
CFT CFArrayGetValueAtIndex(CFT, int);
CFT CFDictionaryGetValue(CFT, CFT);
void CFDictionarySetValue(CFT, CFT, CFT);
void CFDictionarySetInt64(CFT, CFT, long long);
long long CFDictionaryGetInt64(CFT, CFT, int *);
int CFStringGetCString(CFT, char *, int, uint32_t);
void CFRelease(CFT);
// looked up like the hook does (Connectivity never references these, so no copy relocations exist in the car either)
static const void *KCB, *VCB, *ACB;
static int *BAD;

static CFT S(const char *s) { return CFStringCreateWithCString(0, s, 0x08000100u); }
static CFT D(void) { return CFDictionaryCreateMutable(0, 0, KCB, VCB); }
static CFT A(void) { return CFArrayCreateMutable(0, 0, ACB); }
static CFT G(CFT d, const char *k) { CFT s = S(k); CFT v = CFDictionaryGetValue(d, s); CFRelease(s); return v; }
static void SV(CFT d, const char *k, CFT v) { CFT s = S(k); CFDictionarySetValue(d, s, v); CFRelease(s); CFRelease(v); }
static void SI(CFT d, const char *k, long long v) { CFT s = S(k); CFDictionarySetInt64(d, s, v); CFRelease(s); }
static long long GI(CFT d, const char *k) { CFT s = S(k); long long v = CFDictionaryGetInt64(d, s, 0); CFRelease(s); return v; }
static const char *GS(CFT d, const char *k, char *b) { CFT v = G(d, k); b[0] = 0; if (v) CFStringGetCString(v, b, 128, 0); return b; }
static int has(CFT a, const char *s) {
  char b[128];
  for (int i = 0; a && i < CFArrayGetCount(a); i++) { CFStringGetCString(CFArrayGetValueAtIndex(a, i), b, sizeof b, 0); if (!strcmp(b, s)) return 1; }
  return 0;
}

int main(int argc, char **argv) {
  void *h = dlopen("libconn_carplay.so", RTLD_NOW);
  KCB = dlsym(h, "kCFLDictionaryKeyCallBacksCFLTypes"); VCB = dlsym(h, "kCFLDictionaryValueCallBacksCFLTypes");
  ACB = dlsym(h, "kCFLArrayCallBacksCFLTypes"); BAD = dlsym(h, "fake_bad_callbacks");
  int chacha = argc > 1 && !strcmp(argv[1], "chacha");
  static unsigned char session[0x1600];
  for (int i = 0; i < 16; i++) session[0x200 + i] = (unsigned char)(i * 3 + 1);  // the session's master key
  session[0x8d] = 2;
  static int pairing;
  *(void **)(session + 0x3ac) = chacha ? (void *)&pairing : 0;
  char b[128], c[128], e[128];

  // 1. /info
  CFT info = AirPlayCopyServerInfo(session, 0, 0, 0);
  CFT disp = G(info, "displays");
  printf("INFO displays=%d", disp ? CFArrayGetCount(disp) : 0);
  if (disp && CFArrayGetCount(disp) == 2) {
    CFT m = CFArrayGetValueAtIndex(disp, 0), cl = CFArrayGetValueAtIndex(disp, 1);
    printf(" main_uid_ok=%d cluster_uuid=%s cluster_w=%lld cluster_h=%lld cluster_type=%lld edid_removed=%d",
           !strcmp(GS(m, "uid", b), GS(m, "uuid", c)), GS(cl, "uuid", e), GI(cl, "widthPixels"), GI(cl, "heightPixels"),
           GI(cl, "type"), G(cl, "edid") == 0);
  }
  printf(" ext_altScreen=%d urls=%d\n", has(G(info, "extendedFeatures"), "altScreen"),
         G(info, "altScreenSuggestUIURLs") ? CFArrayGetCount(G(info, "altScreenSuggestUIURLs")) : 0);
  CFRelease(info);
  CFT info0 = AirPlayCopyServerInfo(0, 0, 0, 0);  // before any session: no displays, must stay untouched
  printf("INFO_NOSESSION displays=%d ext_altScreen=%d\n", G(info0, "displays") != 0, has(G(info0, "extendedFeatures"), "altScreen"));
  CFRelease(info0);

  // 2. SETUP with the main screen and the cluster stream
  CFT req = D(), feats = A(), streams = A(), s110 = D(), s111 = D();
  CFArrayAppendValue(feats, S("altScreen")); CFArrayAppendValue(feats, S("viewAreas")); CFArrayAppendValue(feats, S("hevc"));
  SV(req, "features", feats);
  SI(s110, "type", 110); SI(s110, "streamConnectionID", 1);
  SI(s111, "type", 111); SI(s111, "streamConnectionID", 777);
  CFArrayAppendValue(streams, s110); CFArrayAppendValue(streams, s111);
  SV(req, "streams", streams);
  CFRelease(s110); CFRelease(s111);
  CFT resp = 0;
  int rc = AirPlayReceiverSessionSetup(session, req, &resp);
  CFT rs = G(resp, "streams");
  long long port111 = 0;
  printf("SETUP rc=%d streams=%d", rc, rs ? CFArrayGetCount(rs) : 0);
  for (int i = 0; rs && i < CFArrayGetCount(rs); i++) {
    CFT e = CFArrayGetValueAtIndex(rs, i);
    printf(" [%lld:%lld]", GI(e, "type"), GI(e, "dataPort"));
    if (GI(e, "type") == 111) port111 = GI(e, "dataPort");
  }
  printf(" enabled_altScreen=%d\n", has(G(resp, "enabledFeatures"), "altScreen"));
  printf("PORT %lld\n", port111);
  fflush(stdout);

  // 3. the fake iPhone streams now; wait for it
  // meanwhile the test may play the iPhone's suggestUI: "S <url> <url> ..." ("S" alone = urls [], the iPhone withdraws)
  char line[512];
  for (;;) {
    if (!fgets(line, sizeof line, stdin)) return 3;
    if (line[0] != 'S') break;
    CFT sp = D(), su = A();
    for (char *t = strtok(line + 1, " \r\n"); t; t = strtok(0, " \r\n")) CFArrayAppendValue(su, S(t));
    SV(sp, "urls", su);
    CFT sc = S("suggestUI"), sr = 0;
    int src = AirPlayReceiverSessionPlatformControl(session, 1, sc, 0, sp, &sr);
    printf("SUGGESTED %ld rc=%d\n", (long)CFArrayGetCount(su), src);
    fflush(stdout);
    CFRelease(sp); CFRelease(sc);
  }
  sleep(1);

  // 4. the iPhone's command about the cluster display, and an ordinary one
  CFT p = D(); SV(p, "uuid", S("4D415043-4C55-5354-4552-303030303031"));
  CFT cmd = S("suggestUI"), r = 0;
  int pc = AirPlayReceiverSessionPlatformControl(session, 1, cmd, 0, p, &r);
  CFT ps = D(), urls = A();
  CFArrayAppendValue(urls, S("maps:/car/instrumentcluster/map")); CFArrayAppendValue(urls, S("maps:/car/instrumentcluster"));
  SV(ps, "urls", urls);
  CFT cmd3 = S("suggestUI");
  int pc3 = AirPlayReceiverSessionPlatformControl(session, 1, cmd3, 0, ps, &r);
  printf("SUGGEST rc=%d\n", pc3);
  CFRelease(ps); CFRelease(cmd3);
  CFT cmd2 = S("requestSiri"), p2 = D();
  int pc2 = AirPlayReceiverSessionPlatformControl(session, 1, cmd2, 0, p2, &r);
  printf("CONTROL cluster_cmd_rc=%d other_cmd_rc=%d\n", pc, pc2);

  // 5. TEARDOWN of the cluster stream
  CFT td = D(), tds = A(), t111 = D();
  SI(t111, "type", 111);
  CFArrayAppendValue(tds, t111);
  SV(td, "streams", tds);
  CFRelease(t111);
  AirPlayReceiverSessionTearDown(session, td, 0, 0);
  printf("TEARDOWN done\nBAD_CALLBACKS %d\n", *BAD);
  CFRelease(td); CFRelease(resp); CFRelease(req); CFRelease(p); CFRelease(p2); CFRelease(cmd); CFRelease(cmd2);
  return 0;
}
