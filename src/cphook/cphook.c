// libcpmap.so - CarPlay instrument-cluster map for BMW NBT Evo (Connectivity, AirPlay 280.33.8 in libconn_carplay.so).
// Preloaded into Connectivity (LD_PRELOAD, by the wrapper boot.sh links at boot). Our own code; facts from our analysis of the
// car's own libconn_carplay.so (sha256 0e12c12ee972...) and the public stream-111 research (luka-dev, joeyQuery, OMKE).
//
// What it does (only with enable=1 in /fs/sda1/mapproject/cpmap.conf and a recognised libconn build; else pure pass-through):
//   /info   (AirPlayCopyServerInfo)          + "altScreen" in extendedFeatures, a second display (the cluster) in displays,
//                                              the main display given uid/initialVideoStreams, altScreenSuggestUIURLs
//   SETUP   (AirPlayReceiverSessionSetup)    + "altScreen" in the response's enabledFeatures when the iPhone proposes it;
//                                              a stream of type 111 is set up here (BMW's code skips that type): key from
//                                              the session (AES or ChaCha, as BMW's own screen), a TCP listener, the port
//                                              opened in BMW's firewall, {type 111, dataPort} added to the response
//   stream  rx111 thread: decrypt + reframe -> map player on 127.0.0.1:34980 -> KOMBI map window (cluster / HUD)
//   UI      showUI {uuid, url} to the iPhone at the first frame; forceKeyFrame if no frame within 3 s; the iPhone's own
//           commands about the cluster display are answered here (BMW's code never sees them)
//   TEARDOWN (AirPlayReceiverSessionTearDown) stops the stream, closes the port, then BMW's teardown
//   firewall (_handleServerOpenPort / _handleServerClosePort, BMW's callbacks): recorded and passed on
#ifdef CPMAP_HOST  // host test build (tests/hook): glibc instead of the QNX declarations
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <poll.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/socket.h>
#define CONF_PATH (getenv("CPMAP_CONF") ? getenv("CPMAP_CONF") : "/tmp/cpmap.conf")
#define TRIES_PATH (getenv("CPMAP_TRIES") ? getenv("CPMAP_TRIES") : "/tmp/cpmap_boot_tries")
#define WANTED_PATH (getenv("CPMAP_WANTED") ? getenv("CPMAP_WANTED") : "/tmp/carplaymap-wanted")
#define LOG_PATH (getenv("CPMAP_LOG") ? getenv("CPMAP_LOG") : "/tmp/cpmap.log")
#define ARROW_PATH (getenv("CPMAP_ARROW") ? getenv("CPMAP_ARROW") : "/tmp/nbt-aad-kombi-nav.shown")
#define ZOOM_LEVEL_PATH (getenv("CPMAP_ZOOM_LEVEL") ? getenv("CPMAP_ZOOM_LEVEL") : "/tmp/cpmap_zoom_level")
#else
#include "qnx65.h"
#define CONF_PATH "/fs/sda1/mapproject/cpmap.conf"
#define TRIES_PATH "/fs/sda1/mapproject/boot_tries"
#define WANTED_PATH "/dev/shmem/carplaymap-wanted"
#define LOG_PATH "/dev/shmem/cpmap.log"
#define ARROW_PATH "/dev/shmem/nbt-aad-kombi-nav.shown"   // st1ng's arrow sender (rgkombi): exists while it shows an arrow
#define ZOOM_LEVEL_PATH "/fs/sda1/mapproject/zoom_level"  // the driver's zoom (steps from the iPhone's default), kept on flash
#endif
#include "rx111.h"

#define EXPORT __attribute__((visibility("default")))
typedef void *CFT;
typedef long long i64;

// ---------------------------------------------------------------------------------------------------------------------------
// configuration: /fs/sda1/mapproject/cpmap.conf, "key=value" lines
static struct {
  int enable, width, height, wphys, hphys, fps, features, port, modern_main, urls, enabled_features, viewareas, showui,
      keyframe_ms, dump, panels, suggest, zoom_in, zoom_delay_ms, turns_guard_ms, zoom_remember, withdraw_keep,
      withdraw_hold_ms;
  char uuid[64], url[128], switch_path[160], turns_url[128], turns_switch[160];
} C;

static void conf_defaults(void) {
  memset(&C, 0, sizeof C);
  C.width = 800; C.height = 480;     // what the map player expects (G30 cluster profile: 800x480 source)
  C.wphys = 160; C.hphys = 96;       // millimetres, ~127 dpi
  C.fps = 30; C.features = 2; C.port = -55031;  // inside the car firewall's open range 49512-65535
  C.modern_main = 1; C.urls = 1; C.enabled_features = 1; C.showui = 1; C.keyframe_ms = 3000; C.dump = 1;
  C.zoom_delay_ms = 2500;
  C.turns_guard_ms = 10000;
  C.zoom_remember = 1;       // the zoom buttons change a saved level, applied whenever the iPhone redraws its cluster UI
  C.withdraw_keep = 1;       // iPhone withdraws with no arrow to show (no route): the map comes back after withdraw_hold_ms
  C.withdraw_hold_ms = 3000;
  strcpy(C.uuid, "4D415043-4C55-5354-4552-303030303031");
  strcpy(C.url, "maps:/car/instrumentcluster/map");
  strcpy(C.turns_url, "maps:/car/instrumentcluster");  // the iPhone's own cluster layout: map + turn card (Apple Maps offers it)
}
static void conf_load(void) {
  conf_defaults();
  int fd = open(CONF_PATH, O_RDONLY);
  if (fd < 0) return;
  static char buf[2048];
  ssize_t n = read(fd, buf, sizeof buf - 1);
  close(fd);
  if (n <= 0) return;
  buf[n] = 0;
  for (char *line = buf; line && *line;) {
    char *next = strchr(line, '\n');
    if (next) *next++ = 0;
    char *eq = strchr(line, '=');
    if (eq && line[0] != '#') {
      *eq = 0;
      const char *k = line, *v = eq + 1;
      int iv = atoi(v);
      if (!strcmp(k, "enable")) C.enable = iv;
      else if (!strcmp(k, "width")) C.width = iv;
      else if (!strcmp(k, "height")) C.height = iv;
      else if (!strcmp(k, "width_mm")) C.wphys = iv;
      else if (!strcmp(k, "height_mm")) C.hphys = iv;
      else if (!strcmp(k, "fps")) C.fps = iv;
      else if (!strcmp(k, "features")) C.features = iv;
      else if (!strcmp(k, "port")) C.port = iv;
      else if (!strcmp(k, "modern_main")) C.modern_main = iv;
      else if (!strcmp(k, "urls")) C.urls = iv;
      else if (!strcmp(k, "enabled_features")) C.enabled_features = iv;
      else if (!strcmp(k, "viewareas")) C.viewareas = iv;
      else if (!strcmp(k, "showui")) C.showui = iv;
      else if (!strcmp(k, "keyframe_ms")) C.keyframe_ms = iv;
      else if (!strcmp(k, "dump")) C.dump = iv;
      else if (!strcmp(k, "panels")) C.panels = iv;
      else if (!strcmp(k, "suggest")) C.suggest = iv;
      else if (!strcmp(k, "zoom_in")) C.zoom_in = iv;
      else if (!strcmp(k, "zoom_delay_ms")) C.zoom_delay_ms = iv;
      else if (!strcmp(k, "uuid") && strlen(v) < sizeof C.uuid) strcpy(C.uuid, v);
      else if (!strcmp(k, "url") && strlen(v) < sizeof C.url) strcpy(C.url, v);
      else if (!strcmp(k, "switch") && strlen(v) < sizeof C.switch_path) strcpy(C.switch_path, v);
      else if (!strcmp(k, "turns_switch") && strlen(v) < sizeof C.turns_switch) strcpy(C.turns_switch, v);
      else if (!strcmp(k, "turns_url") && strlen(v) < sizeof C.turns_url) strcpy(C.turns_url, v);
      else if (!strcmp(k, "turns_guard_ms")) C.turns_guard_ms = iv;
      else if (!strcmp(k, "zoom_remember")) C.zoom_remember = iv;
      else if (!strcmp(k, "withdraw_keep")) C.withdraw_keep = iv;
      else if (!strcmp(k, "withdraw_hold_ms")) C.withdraw_hold_ms = iv;
    }
    line = next;
  }
}

// ---------------------------------------------------------------------------------------------------------------------------
// log: /dev/shmem/cpmap.log (RAM; capped)
static int g_logfd = -1;
static unsigned g_logbytes;
static void logs(const char *s) {
  if (g_logfd < 0) g_logfd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (g_logfd < 0 || g_logbytes > 4u * 1024 * 1024) return;
  size_t n = strlen(s);
  write(g_logfd, s, n);
  write(g_logfd, "\n", 1);
  g_logbytes += (unsigned)n + 1;
}
static void logfmt(const char *fmt, ...) {
  char b[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  logs(b);
}
static uint32_t now_ms(void) {
  struct timespec t = {0, 0};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}

// ---------------------------------------------------------------------------------------------------------------------------
// BMW's library: originals and helpers, looked up in libconn_carplay.so itself (never our own definitions)
static struct {
  CFT (*CopyServerInfo)(void *, void *, void *, int *);
  int (*SessionSetup)(void *, CFT, CFT *);
  void (*SessionTearDown)(void *, CFT, int, void *);
  int (*PlatformControl)(void *, uint32_t, CFT, CFT, CFT, CFT *);
  int (*SendCommand)(void *, CFT, void *, void *);
  void (*OpenPort)(void *, int, int);
  void (*ClosePort)(void *, int, int);
  CFT (*StrCreate)(void *, const char *, uint32_t);
  int (*Equal)(CFT, CFT);
  void (*Release)(CFT);
  CFT (*Retain)(CFT);
  unsigned (*GetTypeID)(CFT);
  unsigned (*ArrayTypeID)(void), (*DictTypeID)(void), (*StringTypeID)(void);
  CFT (*DictGet)(CFT, CFT);
  void (*DictSet)(CFT, CFT, CFT);
  void (*DictRemove)(CFT, CFT);
  void (*DictSetInt64)(CFT, CFT, i64);
  i64 (*DictGetInt64)(CFT, CFT, int *);
  CFT (*DictCreateMutable)(void *, int, const void *, const void *);
  CFT (*DictCopyMutable)(void *, int, CFT);
  CFT (*ArrayCreateMutable)(void *, int, const void *);
  CFT (*ArrayCopyMutable)(void *, int, CFT);
  void (*ArrayAppend)(CFT, CFT);
  int (*ArrayCount)(CFT);
  CFT (*ArrayAt)(CFT, int);
  int (*StrGetC)(CFT, char *, int, uint32_t);
  const void *dictKeyCB, *dictValCB, *arrayCB;
  int (*DeriveAES)(const void *, size_t, uint32_t, uint32_t, uint8_t *, uint8_t *);
  int (*PairDerive)(void *, const void *, size_t, const char *, size_t, size_t, uint8_t *);
  int (*SrvSockOpen)(int, int, int, int, int *, int, int *);
  int (*CtrInit)(void *, const uint8_t *, const uint8_t *);
  int (*CtrUpdate)(void *, const void *, size_t, void *);
  void (*CtrFinal)(void *);
  void (*ChaInit)(void *, const uint8_t *, const uint8_t *);
  void (*ChaAAD)(void *, const void *, size_t);
  size_t (*ChaDecrypt)(void *, const void *, size_t, void *);
  size_t (*ChaVerify)(void *, void *, const void *, int *);
  int ok;      // every symbol found
  int layout;  // the exact libconn build we analysed
} B;

static int g_quiet;
static void *lib_sym(void *h, const char *n, void *self) {
  void *f = h ? dlsym(h, n) : 0;
  if (f && f == self) { if (!g_quiet) logfmt("cpmap: dlsym(%s) returned our own function", n); return 0; }
  if (!f && h && !g_quiet) logfmt("cpmap: missing %s", n);
  return f;
}

EXPORT CFT AirPlayCopyServerInfo(void *, void *, void *, int *);
EXPORT int AirPlayReceiverSessionSetup(void *, CFT, CFT *);
EXPORT void AirPlayReceiverSessionTearDown(void *, CFT, int, void *);
EXPORT int AirPlayReceiverSessionPlatformControl(void *, uint32_t, CFT, CFT, CFT, CFT *);
EXPORT void hook_open_port(void *, int, int) __asm__("_Z21_handleServerOpenPortPvii");
EXPORT void hook_close_port(void *, int, int) __asm__("_Z22_handleServerClosePortPvii");

static volatile int g_init_word;
static void resolve(void) {
  if (__atomic_exchange_n(&g_init_word, 1, __ATOMIC_ACQ_REL)) {
    while (__atomic_load_n(&g_init_word, __ATOMIC_ACQUIRE) == 1) usleep(1000);
    return;
  }
  static int attempts;
  attempts++;
  conf_load();
  // Never at load time (visit 2, 2nd boot: dlopen from the constructor failed while Connectivity was still starting, so
  // every lookup failed). Resolved on the first call from Connectivity, and retried on later calls until complete.
  void *h = dlopen("libconn_carplay.so", RTLD_NOW);
  if (!h) {
    const char *e = dlerror();
    if (attempts <= 3) logfmt("cpmap: dlopen(libconn_carplay.so) failed (attempt %d): %s", attempts, e ? e : "?");
    h = dlopen("/opt/conn/lib/carplay/devctrl/libconn_carplay.so", RTLD_NOW);
  }
  int via_global = 0;
#ifndef CPMAP_HOST
  if (!h) {  // second way: the global symbol table (unhooked names resolve to libconn; hooked ones are placed below)
    h = dlopen(0, RTLD_NOW);
    via_global = h != 0;
  }
#endif
  g_quiet = attempts > 3 || via_global;
#define S(field, name, self) *(void **)&B.field = lib_sym(h, name, (void *)(self))
  S(CopyServerInfo, "AirPlayCopyServerInfo", AirPlayCopyServerInfo);
  S(SessionSetup, "AirPlayReceiverSessionSetup", AirPlayReceiverSessionSetup);
  S(SessionTearDown, "AirPlayReceiverSessionTearDown", AirPlayReceiverSessionTearDown);
  S(PlatformControl, "AirPlayReceiverSessionPlatformControl", AirPlayReceiverSessionPlatformControl);
  S(SendCommand, "AirPlayReceiverSessionSendCommand", 0);
  S(OpenPort, "_Z21_handleServerOpenPortPvii", hook_open_port);
  S(ClosePort, "_Z22_handleServerClosePortPvii", hook_close_port);
  S(StrCreate, "CFStringCreateWithCString", 0);
  S(Equal, "CFEqual", 0);
  S(Release, "CFRelease", 0);
  S(Retain, "CFRetain", 0);
  S(GetTypeID, "CFGetTypeID", 0);
  S(ArrayTypeID, "CFArrayGetTypeID", 0);
  S(DictTypeID, "CFDictionaryGetTypeID", 0);
  S(StringTypeID, "CFStringGetTypeID", 0);
  S(DictGet, "CFDictionaryGetValue", 0);
  S(DictSet, "CFDictionarySetValue", 0);
  S(DictRemove, "CFDictionaryRemoveValue", 0);
  S(DictSetInt64, "CFDictionarySetInt64", 0);
  S(DictGetInt64, "CFDictionaryGetInt64", 0);
  S(DictCreateMutable, "CFDictionaryCreateMutable", 0);
  S(DictCopyMutable, "CFDictionaryCreateMutableCopy", 0);
  S(ArrayCreateMutable, "CFArrayCreateMutable", 0);
  S(ArrayCopyMutable, "CFArrayCreateMutableCopy", 0);
  S(ArrayAppend, "CFArrayAppendValue", 0);
  S(ArrayCount, "CFArrayGetCount", 0);
  S(ArrayAt, "CFArrayGetValueAtIndex", 0);
  S(StrGetC, "CFStringGetCString", 0);
  S(dictKeyCB, "kCFLDictionaryKeyCallBacksCFLTypes", 0);
  S(dictValCB, "kCFLDictionaryValueCallBacksCFLTypes", 0);
  S(arrayCB, "kCFLArrayCallBacksCFLTypes", 0);
  S(DeriveAES, "AirPlay_DeriveAESKeySHA512ForScreen", 0);
  S(PairDerive, "PairingSessionDeriveKey", 0);
  S(SrvSockOpen, "ServerSocketOpen", 0);
  S(CtrInit, "AES_CTR_Init", 0);
  S(CtrUpdate, "AES_CTR_Update", 0);
  S(CtrFinal, "AES_CTR_Final", 0);
  S(ChaInit, "chacha20_poly1305_init_64x64", 0);
  S(ChaAAD, "chacha20_poly1305_add_aad", 0);
  S(ChaDecrypt, "chacha20_poly1305_decrypt", 0);
  S(ChaVerify, "chacha20_poly1305_verify", 0);
#undef S
#ifndef CPMAP_HOST
  if (via_global) {
    // The six functions we replace cannot be looked up globally (that finds ours). For the analysed build only, place them
    // from libconn's base address, found through an unhooked export and confirmed by two more known offsets.
    uintptr_t a = (uintptr_t)dlsym(h, "AirPlayReceiverSessionScreen_CopyDisplaysInfo");
    uintptr_t base = a ? a - 0x59c88 : 0;
    if (base && (uintptr_t)dlsym(h, "AirPlayReceiverSessionSendCommand") == base + 0x51078 &&
        (uintptr_t)dlsym(h, "AirPlayReceiverSessionForceKeyFrame") == base + 0x51b88) {
      *(uintptr_t *)&B.CopyServerInfo = base + 0x41180;
      *(uintptr_t *)&B.SessionSetup = base + 0x567a8;
      *(uintptr_t *)&B.SessionTearDown = base + 0x50c48;
      *(uintptr_t *)&B.PlatformControl = base + 0x3b520;
      *(uintptr_t *)&B.OpenPort = base + 0x3760c;
      *(uintptr_t *)&B.ClosePort = base + 0x2edb0;
      if (attempts <= 3) logfmt("cpmap: libconn located through the global symbol table (base %#lx)", (unsigned long)base);
    } else if (attempts <= 3) {
      logs("cpmap: libconn not found through the global symbol table either");
    }
  }
#endif
  void **p = (void **)&B;
  B.ok = 1;
  for (unsigned i = 0; i < (unsigned)((char *)&B.ok - (char *)&B) / sizeof(void *); ++i)
    if (!p[i]) B.ok = 0;
  // The session field offsets used below (master key +0x200, pair-verify session +0x3ac, address family +0x8d, the
  // command-ready flag +0x396) belong to the analysed build. Recognise it by the distances between three exported functions.
  uintptr_t setup = (uintptr_t)B.SessionSetup, info = (uintptr_t)B.CopyServerInfo, td = (uintptr_t)B.SessionTearDown;
#ifdef CPMAP_HOST
  B.layout = B.ok;  // the fake library has its own layout
  (void)setup; (void)info; (void)td;
#else
  B.layout = B.ok && setup - info == 0x567a8 - 0x41180 && setup - td == 0x567a8 - 0x50c48;
#endif
  if (attempts <= 3 || B.ok)
    logfmt("cpmap: resolve #%d in pid %d: symbols %s, libconn build %s, enable=%d (display %dx%d, port %d)", attempts,
           (int)getpid(), B.ok ? "ok" : "MISSING (retried at the next call)", B.layout ? "recognised" : "not recognised",
           C.enable, C.width, C.height, C.port);
  // complete: done for good; incomplete: the next call tries again (BMW's functions found so far are already usable)
  __atomic_store_n(&g_init_word, B.ok ? 2 : 0, __ATOMIC_RELEASE);
}
// The original BMW function for a pass-through: retries the lookup if it is still missing.
#define ORIG(field) (B.field ? B.field : (resolve(), B.field))
// The iDrive row "Map in cluster instead of arrows" (st1ng's menu, file cluster_map): the cluster is announced to the
// iPhone only while it is on (read at every CarPlay connection). Without a configured switch file: always on.
static int map_switch_on(void) {
  if (!C.switch_path[0]) return 1;
  return access(C.switch_path, F_OK) == 0;
}
static int active(void) {
  if (__atomic_load_n(&g_init_word, __ATOMIC_ACQUIRE) != 2) resolve();
  return C.enable && B.ok && B.layout;
}

// ---------------------------------------------------------------------------------------------------------------------------
// small CF helpers (objects made with BMW's own callbacks, so they behave like the library's own)
static CFT S_(const char *s) { return B.StrCreate(0, s, 0x08000100u /* UTF-8 */); }
static CFT newdict(void) { return B.DictCreateMutable(0, 0, B.dictKeyCB, B.dictValCB); }
static CFT newarray(void) { return B.ArrayCreateMutable(0, 0, B.arrayCB); }
static CFT get(CFT d, const char *k) { CFT ks = S_(k); CFT v = ks ? B.DictGet(d, ks) : 0; if (ks) B.Release(ks); return v; }
static void set(CFT d, const char *k, CFT v) { CFT ks = S_(k); if (ks && v) B.DictSet(d, ks, v); if (ks) B.Release(ks); }
static void set_str(CFT d, const char *k, const char *v) { CFT s = S_(v); set(d, k, s); if (s) B.Release(s); }
static void set_int(CFT d, const char *k, i64 v) { CFT ks = S_(k); if (ks) { B.DictSetInt64(d, ks, v); B.Release(ks); } }
static void del(CFT d, const char *k) { CFT ks = S_(k); if (ks) { B.DictRemove(d, ks); B.Release(ks); } }
static i64 get_int(CFT d, const char *k, int *err) { CFT ks = S_(k); i64 v = ks ? B.DictGetInt64(d, ks, err) : 0; if (!ks && err) *err = -1; if (ks) B.Release(ks); return v; }
static int is_type(CFT o, unsigned (*tid)(void)) { return o && B.GetTypeID(o) == tid(); }
static void append_str(CFT a, const char *s) { CFT v = S_(s); if (v) { B.ArrayAppend(a, v); B.Release(v); } }
static int array_has_str(CFT a, const char *s) {
  if (!is_type(a, B.ArrayTypeID)) return 0;
  CFT v = S_(s);
  int n = B.ArrayCount(a), found = 0;
  for (int i = 0; i < n && !found; ++i) found = B.Equal(B.ArrayAt(a, i), v);
  B.Release(v);
  return found;
}
static void cstr(CFT s, char *out, int cap) {
  out[0] = 0;
  if (is_type(s, B.StringTypeID)) B.StrGetC(s, out, cap, 0x08000100u);
}
// one-line description of a plist (keys and simple values), for the log
static void describe(CFT o, char *out, size_t cap, int depth) {
  size_t n = strlen(out);
  if (n + 32 >= cap) return;
  if (!o) { strcat(out, "null"); return; }
  if (is_type(o, B.StringTypeID)) { char s[96]; cstr(o, s, sizeof s); snprintf(out + n, cap - n, "\"%s\"", s); return; }
  if (is_type(o, B.ArrayTypeID)) {
    int c = B.ArrayCount(o);
    strcat(out, "[");
    for (int i = 0; i < c && depth < 4; ++i) { if (i) strcat(out, ","); describe(B.ArrayAt(o, i), out, cap, depth + 1); }
    strcat(out, "]");
    return;
  }
  if (is_type(o, B.DictTypeID)) { snprintf(out + n, cap - n, "{dict}"); return; }
  snprintf(out + n, cap - n, "<%u>", B.GetTypeID(o));
}
static void log_keys(const char *what, CFT d, const char *const *keys) {
  static char line[1400];
  snprintf(line, sizeof line, "cpmap: %s:", what);
  for (const char *const *k = keys; *k; ++k) {
    CFT v = get(d, *k);
    if (!v) continue;
    size_t n = strlen(line);
    if (n + 64 >= sizeof line) break;
    snprintf(line + n, sizeof line - n, " %s=", *k);
    int err = 0;
    i64 iv = (is_type(v, B.StringTypeID) || is_type(v, B.ArrayTypeID) || is_type(v, B.DictTypeID)) ? 0 : get_int(d, *k, &err);
    if (is_type(v, B.StringTypeID) || is_type(v, B.ArrayTypeID) || is_type(v, B.DictTypeID)) describe(v, line, sizeof line, 0);
    else snprintf(line + strlen(line), sizeof line - strlen(line), "%lld", iv);
  }
  logs(line);
}

// ---------------------------------------------------------------------------------------------------------------------------
// firewall: BMW's callbacks (the library takes their address through the dynamic linker, so they arrive here)
static void *g_fw_ctx;
static int g_fw_type = -1;
static int X_running_without_fw(void);
static int X_port(void);
static void X_mark_fw(void);
EXPORT void hook_open_port(void *ctx, int port, int type) {
  if (__atomic_load_n(&g_init_word, __ATOMIC_ACQUIRE) != 2) resolve();
  g_fw_ctx = ctx;
  g_fw_type = type;
  logfmt("cpmap: firewall open port %d type %d", port, type);
  if (ORIG(OpenPort)) B.OpenPort(ctx, port, type);
  // our stream was set up before BMW's first firewall call: open its port now
  if (B.OpenPort && X_running_without_fw()) {
    logfmt("cpmap: firewall context arrived late: opening port %d now", X_port());
    B.OpenPort(ctx, X_port(), type);
    X_mark_fw();
  }
}
EXPORT void hook_close_port(void *ctx, int port, int type) {
  if (__atomic_load_n(&g_init_word, __ATOMIC_ACQUIRE) != 2) resolve();
  logfmt("cpmap: firewall close port %d type %d", port, type);
  if (ORIG(ClosePort)) B.ClosePort(ctx, port, type);
}

// ---------------------------------------------------------------------------------------------------------------------------
// /info
static CFT cluster_display(CFT main_display) {
  CFT d = main_display ? B.DictCopyMutable(0, 0, main_display) : newdict();
  if (!d) return 0;
  del(d, "edid");
  del(d, "primaryInputDevice");
  set_str(d, "uuid", C.uuid);
  set_str(d, "uid", C.uuid);
  set_str(d, "name", "Instrument Cluster");
  set_int(d, "type", 111);
  set_int(d, "widthPixels", C.width);
  set_int(d, "heightPixels", C.height);
  set_int(d, "widthPhysical", C.wphys);
  set_int(d, "heightPhysical", C.hphys);
  set_int(d, "maxFPS", C.fps);
  set_int(d, "features", C.features);
  CFT props = newarray();
  if (props) { append_str(props, "Instrument Cluster"); append_str(props, "showsInstruments"); set(d, "properties", props); B.Release(props); }
  CFT vs = newarray(), v = newdict();
  if (vs && v) {
    set_str(v, "uuid", C.uuid);
    set_int(v, "originXPixels", 0);
    set_int(v, "originYPixels", 0);
    set_int(v, "zIndex", 0);
    B.ArrayAppend(vs, v);
    set(d, "initialVideoStreams", vs);
  }
  if (v) B.Release(v);
  if (vs) B.Release(vs);
  if (C.url[0]) set_str(d, "initialURL", C.url);
  return d;
}
static CFT modern_main(CFT main_display) {
  CFT uuid = get(main_display, "uuid");
  if (!is_type(uuid, B.StringTypeID)) return 0;  // never fabricate the main display's identity
  CFT d = B.DictCopyMutable(0, 0, main_display);
  if (!d) return 0;
  set(d, "uid", uuid);
  CFT vs = newarray(), v = newdict();
  if (vs && v) {
    set(v, "uuid", uuid);
    set_int(v, "originXPixels", 0);
    set_int(v, "originYPixels", 0);
    set_int(v, "zIndex", 0);
    B.ArrayAppend(vs, v);
    set(d, "initialVideoStreams", vs);
  }
  if (v) B.Release(v);
  if (vs) B.Release(vs);
  return d;
}
static const char *const kInfoKeys[] = {"sourceVersion", "features", "statusFlags", "extendedFeatures", "displays", "model",
                                        "name", "altScreenSuggestUIURLs", 0};

EXPORT CFT AirPlayCopyServerInfo(void *session, void *a2, void *a3, int *err) {
  int on = active();
  CFT (*orig)(void *, void *, void *, int *) = ORIG(CopyServerInfo);
  if (!orig) { logs("cpmap: FATAL original AirPlayCopyServerInfo not found"); if (err) *err = -1; return 0; }
  CFT info = orig(session, a2, a3, err);
  if (!on || !info) return info;
  // The cluster stays announced for the whole session, whatever the menu row says (visit 3: switching it off made /info
  // drop the display; the iPhone re-reads /info, withdrew its cluster UI, and the map did not come back when switched on).
  // The row only decides what is SHOWN (forward_now): map or the arrows, at once.
  static unsigned served;
  served++;
  if (served <= 3 || served % 20 == 0) logfmt("cpmap: /info served (#%u), map row %s", served, map_switch_on() ? "on" : "off");
  static int dumped;
  if (C.dump && dumped < 2) { dumped++; log_keys("/info before", info, kInfoKeys); }
  CFT displays = get(info, "displays");
  if (!is_type(displays, B.ArrayTypeID) || B.ArrayCount(displays) < 1) {
    logs("cpmap: /info has no displays (no session yet): left unchanged");
    return info;
  }
  CFT main_display = B.ArrayAt(displays, 0);
  CFT mainM = C.modern_main ? modern_main(main_display) : 0;
  CFT cluster = cluster_display(main_display);
  CFT nd = newarray();
  if (!cluster || !nd || (C.modern_main && !mainM)) {
    logs("cpmap: /info: could not build the display list: left unchanged");
  } else {
    B.ArrayAppend(nd, mainM ? mainM : main_display);
    B.ArrayAppend(nd, cluster);
    set(info, "displays", nd);
    if (C.panels) set(info, "displayPanels", nd);
    CFT ext = get(info, "extendedFeatures");
    CFT ne = is_type(ext, B.ArrayTypeID) ? B.ArrayCopyMutable(0, 0, ext) : newarray();
    if (ne) {
      if (!array_has_str(ne, "altScreen")) append_str(ne, "altScreen");
      if (C.viewareas && !array_has_str(ne, "viewAreas")) append_str(ne, "viewAreas");
      set(info, "extendedFeatures", ne);
      B.Release(ne);
    }
    if (C.urls) {
      CFT u = newarray();
      if (u) {
        append_str(u, "maps:/car/instrumentcluster");
        append_str(u, "maps:/car/instrumentcluster/map");
        append_str(u, "maps:/car/instrumentcluster/instructioncard");
        set(info, "altScreenSuggestUIURLs", u);
        B.Release(u);
      }
    }
    if (C.dump && dumped < 3) { dumped++; log_keys("/info after", info, kInfoKeys); }
  }
  if (mainM) B.Release(mainM);
  if (cluster) B.Release(cluster);
  if (nd) B.Release(nd);
  return info;
}

// ---------------------------------------------------------------------------------------------------------------------------
// the stream-111 receiver
static struct {
  void *session;
  int listen_fd, conn_fd, port, running, fw_open;
  volatile int stop, first_frame, showui_sent, waited_note, rx_done;
  pthread_t thread;
  rx111_keys keys;
  uint32_t started_ms;
} X = {.listen_fd = -1, .conn_fd = -1};
static int X_running_without_fw(void) { return X.running && !X.fw_open; }
static int X_port(void) { return X.port; }
static void X_mark_fw(void) { X.fw_open = 1; }
static pthread_mutex_t g_x_lock;
static volatile int g_lock_ready;

static void x_lock(void) {
  if (!__atomic_exchange_n(&g_lock_ready, 1, __ATOMIC_ACQ_REL)) pthread_mutex_init(&g_x_lock, 0);
  pthread_mutex_lock(&g_x_lock);
}
static void x_unlock(void) { pthread_mutex_unlock(&g_x_lock); }

static volatile int g_suggested;    // the iPhone offered cluster UIs (suggestUI): answer with showUI
static char g_suggest_url[160];
// The iDrive row "Map with turns and street names" (file cluster_turns, cpmap.conf turns_switch): ask the iPhone for its cluster
// page with the turn card (turns_url, default maps:/car/instrumentcluster) instead of the map-only page. Only when the iPhone
// itself offered that page in its latest suggestUI, and never at the first showUI (that one stays the proven map page). If the
// iPhone withdraws its cluster UI within turns_guard_ms after we asked for the turn page, the turn page is off for this session
// (the map page again, as without the row). Row off or no turns_switch configured: exactly the behaviour before the row.
static volatile int g_turns_offered, g_turns_failed;
static volatile uint32_t g_turns_sent_ms;
// The iPhone redraws its cluster UI at its default zoom when it changes it (route start / end: suggestUI) and when we ask for a
// page (showUI). Every such event bumps g_ui_seq; ui_thread then re-applies the driver's zoom level (g_zoom_level steps from
// the default, saved in ZOOM_LEVEL_PATH by the zoom buttons; without a saved level: zoom_in).
static volatile unsigned g_ui_seq;
static volatile uint32_t g_withdrawn_ms;  // the iPhone withdrew its cluster UI at this time (withdraw_keep decides)
static int g_zoom_level;
static void zoom_level_load(void) {
  g_zoom_level = C.zoom_in;
  if (C.zoom_remember) {
    int fd = open(ZOOM_LEVEL_PATH, O_RDONLY);
    if (fd >= 0) {
      char b[16];
      ssize_t n = read(fd, b, sizeof b - 1);
      close(fd);
      if (n > 0) { b[n] = 0; g_zoom_level = atoi(b); }
    }
  }
  if (g_zoom_level > 12) g_zoom_level = 12;
  if (g_zoom_level < -12) g_zoom_level = -12;
}
static void zoom_level_save(void) {
  if (!C.zoom_remember) return;
  int fd = open(ZOOM_LEVEL_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;
  char b[16];
  int n = snprintf(b, sizeof b, "%d\n", g_zoom_level);
  write(fd, b, n);
  close(fd);
}
static int turns_row_on(void) { return C.turns_switch[0] && access(C.turns_switch, F_OK) == 0; }
static const char *choose_url(void) {
  if (turns_row_on() && g_turns_offered && !g_turns_failed && C.turns_url[0]) return C.turns_url;
  // our configured URL when it is the suggested page plus options (e.g. ...map?maneuverLayout=...), else the suggestion
  if (g_suggest_url[0] && strncmp(C.url, g_suggest_url, strlen(g_suggest_url)) != 0) return g_suggest_url;
  return C.url;
}
static void send_cmd_url(const char *type, int with_url, const char *url);
static void send_cmd(const char *type, int with_url) { send_cmd_url(type, with_url, C.url); }
static char g_last_url[160];  // the page last asked for with showUI (this stream)
static void send_cmd_url(const char *type, int with_url, const char *url) {
  if (!X.session) return;
  if (with_url) g_ui_seq++;  // a page asked for: drawn at the default zoom
  if (with_url && strlen(url) < sizeof g_last_url) {
    strcpy(g_last_url, url);
    if (C.turns_url[0] && !strcmp(url, C.turns_url)) g_turns_sent_ms = now_ms() ? now_ms() : 1;
  }
  CFT cmd = newdict(), params = newdict();
  if (!cmd || !params) { if (cmd) B.Release(cmd); if (params) B.Release(params); return; }
  set_str(cmd, "type", type);
  set_str(params, "uuid", C.uuid);
  if (with_url) set_str(params, "url", url);
  set(cmd, "params", params);
  int rc = B.SendCommand(X.session, cmd, 0, 0);
  logfmt("cpmap: sent %s%s%s to the iPhone: %d", type, with_url ? " " : "", with_url ? url : "", rc);
  B.Release(params);
  B.Release(cmd);
}

static void send_zoom(int in) {
  if (!X.session) return;
  CFT cmd = newdict(), params = newdict();
  if (!cmd || !params) { if (cmd) B.Release(cmd); if (params) B.Release(params); return; }
  set_str(cmd, "type", "changeMapZoomLevel");
  set_str(params, "uuid", C.uuid);
  set_int(params, "zoomDirection", in ? 0 : 1);
  set(cmd, "params", params);
  int rc = B.SendCommand(X.session, cmd, 0, 0);
  logfmt("cpmap: sent changeMapZoomLevel %s to the iPhone: %d at %u ms", in ? "in" : "out", rc, now_ms());
  B.Release(params);
  B.Release(cmd);
}
#ifdef CPMAP_HOST
#define ZOOM_IN_FILE (getenv("CPMAP_ZOOM_IN") ? getenv("CPMAP_ZOOM_IN") : "/tmp/cpmap-zoom-in")
#define ZOOM_OUT_FILE (getenv("CPMAP_ZOOM_OUT") ? getenv("CPMAP_ZOOM_OUT") : "/tmp/cpmap-zoom-out")
#else
#define ZOOM_IN_FILE "/dev/shmem/cpmap-zoom-in"    // one step in / out per file appearing (maptool.sh zoom-in / zoom-out,
#define ZOOM_OUT_FILE "/dev/shmem/cpmap-zoom-out"  // later an iDrive row); the file is removed when the step is sent
#endif

static long cha_open(const uint8_t key[32], const uint8_t nonce[8], const uint8_t *aad, size_t aad_len, uint8_t *buf,
                     size_t len) {
  static uint64_t ctx[64];  // BMW's ChaCha20-Poly1305 context (its screen keeps it in < 236 bytes)
  int err = 0;
  B.ChaInit(ctx, key, nonce);
  B.ChaAAD(ctx, aad, aad_len);
  size_t n = B.ChaDecrypt(ctx, buf, len - 16, buf);
  size_t m = B.ChaVerify(ctx, buf + n, buf + len - 16, &err);
  return (err == 0 && n + m == len - 16) ? (long)(len - 16) : -1;
}
static int ctr_init(void *c, const uint8_t k[16], const uint8_t n[16]) { return B.CtrInit(c, k, n); }
static int ctr_update(void *c, const void *s, size_t l, void *d) { return B.CtrUpdate(c, s, l, d); }
static void ctr_final(void *c) { B.CtrFinal(c); }

static rx111_player g_player = {-1, 0, 0};
// The cluster map is "available" while the iPhone offers a cluster UI (suggestUI with URLs; an empty list withdraws it).
// Only then are frames forwarded and the marker WANTED_PATH set, which st1ng's arrow sender reads: it steps aside only while
// the map is really available, so without a map the driver gets the arrows.
static volatile int g_ui_available = 1;
static volatile int g_forwarding;
static int forward_now(void) {
  static int last = -1;
  int sw = map_switch_on();
  if (sw != last) { last = sw; logfmt("cpmap: map row is %s", sw ? "ON (map)" : "OFF (arrows)"); }
  return g_ui_available && sw;
}
static int sink(void *user, int kind, const uint8_t *au, size_t len, uint64_t pts) {
  if (!forward_now()) {
    rx111_player *p = (rx111_player *)user;
    if (p->fd >= 0) {  // release the player: it runs the factory cleanup and frees the KOMBI
      rx111_player_sink(user, 3, 0, 0, 0);
      rx111_player_close(p);
      logs("cpmap: cluster map not available: player released (arrows can show)");
    }
    X.first_frame = 0;
    return -1;
  }
  int rc = rx111_player_sink(user, kind, au, len, pts);
  if (kind == 2 && rc == 0 && !X.first_frame) X.first_frame = 1;  // a frame really reached the player
  if (rc != 0) X.first_frame = 0;                                  // player gone: ask for key frames again
  return rc;
}

static void *rx_thread(void *unused) {
  (void)unused;
  rx111_env env = {ctr_init, ctr_update, ctr_final, cha_open, logs, now_ms};
  rx111_stats st;
  uint32_t t0 = now_ms();
  // wait for the iPhone to connect (up to 30 s), asking for a key frame while waiting
  while (!X.stop) {
    struct pollfd p = {X.listen_fd, POLLIN, 0};
    int r = poll(&p, 1, 250);
    if (r > 0) {
      X.conn_fd = accept(X.listen_fd, 0, 0);
      if (X.conn_fd >= 0) {  // make it blocking: it inherits O_NONBLOCK from BMW's listener
        int fl = fcntl(X.conn_fd, F_GETFL, 0);
        if (fl >= 0 && (fl & O_NONBLOCK)) { fcntl(X.conn_fd, F_SETFL, fl & ~O_NONBLOCK); logfmt("cpmap: stream 111 socket was non-blocking (flags %#x): now blocking", fl); }
      }
      break;
    }
    if (now_ms() - t0 > 30000 && !X.waited_note) { X.waited_note = 1; logs("cpmap: still waiting for the iPhone to connect stream 111 (30 s)"); }
  }
  if (X.conn_fd >= 0) {
    logfmt("cpmap: stream 111 connected after %u ms", now_ms() - t0);
    rx111_keys k = X.keys;
    X.started_ms = now_ms();
    // the receiver runs here; showUI / forceKeyFrame are sent from ui_thread
    rx111_run(X.conn_fd, &k, &env, sink, &g_player, &X.stop, &st);
    logfmt("cpmap: stream 111 finished: records %u frames %u idr %u auth_failures %u player_packets %u", st.records, st.frames,
         st.idr, st.auth_failures, st.player_packets);
    rx111_player_close(&g_player);
  }
  X.rx_done = 1;
  unlink(WANTED_PATH);
  g_forwarding = 0;
  return 0;
}

static pthread_t g_ui;
// The iPhone streams the cluster map only after the car picks a UI for that display (visit 2: it sent codec configurations
// and suggestUI with the cluster URLs, then waited). So: showUI as soon as the iPhone suggests (or 1.5 s after connecting),
// requestUI as a second try if no frame follows, and key-frame requests after that.
static void *ui_thread(void *unused) {
  (void)unused;
  uint32_t t_show = 0, last_kf = 0, t_first = 0, last_zoom = 0, t_ui = 0, last_arrow = 0;
  int kf_sent = 0, suggest_answered = 0, zoom_applied = 0;
  unsigned seen_seq = 0;
  zoom_level_load();
  logfmt("cpmap: zoom level %d (%s)", g_zoom_level, C.zoom_remember ? "saved by the zoom buttons, else zoom_in" : "zoom_in");
  while (!X.stop) {
    usleep(50000);
    if (X.rx_done && (X.showui_sent || !C.showui || X.conn_fd < 0)) break;
    if (X.conn_fd < 0) continue;
    uint32_t now = now_ms();
    {
      int fw = forward_now() && !X.rx_done;
      if (fw != g_forwarding) {
        g_forwarding = fw;
        if (fw) {
          int fd = open(WANTED_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
          if (fd >= 0) close(fd);
          logs("cpmap: cluster map available: marker set");
          if (X.showui_sent) {  // it came back: show it again and ask for a key frame
            send_cmd_url(C.showui == 2 ? "requestUI" : "showUI", 1, choose_url());
            kf_sent = 0;
            last_kf = 0;
            t_show = now - (uint32_t)C.keyframe_ms;
          }
        } else {
          unlink(WANTED_PATH);
          logs("cpmap: cluster map not available: marker cleared");
        }
      }
    }
    // showui=1: showUI the moment the stream is accepted (as the working OMKE receiver does), and again when the iPhone
    // suggests its cluster UIs; showui=2: requestUI instead; 0: never
    if (C.showui && !X.showui_sent) {
      X.showui_sent = 1;
      t_show = now;
      send_cmd_url(C.showui == 2 ? "requestUI" : "showUI", 1, C.url);
    }
    if (C.showui && g_suggested && !suggest_answered) {
      suggest_answered = 1;
      t_show = now;
      send_cmd_url(C.showui == 2 ? "requestUI" : "showUI", 1, choose_url());
    }
    // "Map with turns and street names" switched on/off, the iPhone (no longer) offering the turn page, or the turn page given up:
    // ask for the other page at once (only while the map is shown; with the row never used this never fires)
    if (C.turns_switch[0]) {
      static int last_row = -1;
      int r = turns_row_on();
      if (r != last_row) {
        last_row = r;
        logfmt("cpmap: turns row is %s%s", r ? "ON" : "OFF",
               r && !g_turns_offered ? " (turn page used once the iPhone offers it)" : r && g_turns_failed ? " (given up this session)" : "");
      }
    }
    if (C.showui && X.showui_sent && suggest_answered && g_forwarding && C.turns_url[0]) {
      const char *u = choose_url();
      if (strcmp(u, g_last_url) && (!strcmp(u, C.turns_url) || !strcmp(g_last_url, C.turns_url))) {
        logfmt("cpmap: cluster page change: %s -> %s", g_last_url, u);
        send_cmd_url(C.showui == 2 ? "requestUI" : "showUI", 1, u);
        X.first_frame = 0;  // key frames for the new page
        kf_sent = 0;
        last_kf = 0;
        t_show = now - (uint32_t)C.keyframe_ms;
      }
    }
    // withdrawn cluster UI: the arrows take over (g_ui_available = 0). With no arrow shown for withdraw_hold_ms (no route, e.g.
    // right after the route ended: the arrows have nothing to draw) the map comes back: the iPhone keeps streaming the cluster
    // display, and "came back" above asks for the page again. During a route the arrows stay until the iPhone offers its UI.
    if (C.withdraw_keep && g_withdrawn_ms && !g_ui_available) {
      if (access(ARROW_PATH, F_OK) == 0) last_arrow = now;
      uint32_t w = g_withdrawn_ms;
      uint32_t quiet = (last_arrow && now - last_arrow < now - w) ? now - last_arrow : now - w;
      if (w && quiet > (uint32_t)C.withdraw_hold_ms) {
        g_withdrawn_ms = 0;
        g_ui_available = 1;
        logfmt("cpmap: withdrawn, but no arrow to show for %u ms (no route): the map comes back", quiet);
      }
    }
    // zoom: the driver's level (g_zoom_level steps from the iPhone's default) once the map really shows, again after every
    // redraw of the iPhone's cluster UI (g_ui_seq); the zoom buttons step at once and change the saved level
    if (g_ui_seq != seen_seq) {
      seen_seq = g_ui_seq;
      t_ui = now;
      if (zoom_applied) logfmt("cpmap: the iPhone redraws its cluster UI: zoom level %d again", g_zoom_level);
      zoom_applied = 0;
    }
    if (!X.first_frame) t_first = 0;
    if (X.first_frame && g_forwarding) {
      if (!t_first) t_first = now;
      if (zoom_applied != g_zoom_level && now - t_first > (uint32_t)C.zoom_delay_ms && now - t_ui > (uint32_t)C.zoom_delay_ms &&
          now - last_zoom > 400) {
        int in = g_zoom_level > zoom_applied;
        zoom_applied += in ? 1 : -1;
        last_zoom = now;
        send_zoom(in);
      }
    }
    for (int in = 1; in >= 0; --in) {
      const char *f = in ? ZOOM_IN_FILE : ZOOM_OUT_FILE;
      if (access(f, F_OK) != 0) continue;
      unlink(f);
      send_zoom(in);
      zoom_applied += in ? 1 : -1;
      if (in ? g_zoom_level < 12 : g_zoom_level > -12) g_zoom_level += in ? 1 : -1;
      zoom_level_save();
      logfmt("cpmap: zoom button %s: level %d%s at %u ms", in ? "in" : "out", g_zoom_level, C.zoom_remember ? " (saved)" : "", now_ms());
    }
    // until frames really reach the player (it may start later than the stream): a key-frame request every keyframe_ms
    if (!X.first_frame && C.keyframe_ms > 0 && kf_sent < 400 && now - t_show > (uint32_t)C.keyframe_ms &&
        now - last_kf > (uint32_t)C.keyframe_ms) {
      last_kf = now;
      kf_sent++;
      send_cmd("forceKeyFrame", 0);
    }
  }
  return 0;
}

static void stop_stream(const char *why) {
  x_lock();
  if (X.running) {
    logfmt("cpmap: stopping stream 111 (%s)", why);
    X.stop = 1;
    if (X.conn_fd >= 0) close(X.conn_fd);  // unblocks recv
    pthread_join(X.thread, 0);
    pthread_join(g_ui, 0);
    if (X.listen_fd >= 0) close(X.listen_fd);
    if (X.fw_open && g_fw_ctx) B.ClosePort(g_fw_ctx, X.port, g_fw_type);
    X.listen_fd = X.conn_fd = -1;
    X.running = X.fw_open = 0;
    X.session = 0;
  }
  x_unlock();
}

static int start_stream(void *session, CFT desc, CFT response) {
  int err = 0;
  i64 conn = get_int(desc, "streamConnectionID", &err);
  if (err || !conn) { logs("cpmap: stream 111 without streamConnectionID: not set up"); return -1; }
  stop_stream("new SETUP");
  x_lock();
  memset(&X.keys, 0, sizeof X.keys);
  void *pairing = *(void **)((char *)session + 0x3ac);
  if (pairing) {
    char salt[64];
    snprintf(salt, sizeof salt, "DataStream-Salt%llu", (unsigned long long)conn);
    const char *info = "DataStream-Output-Encryption-Key";
    err = B.PairDerive(pairing, salt, strlen(salt), info, strlen(info), 32, X.keys.key);
    X.keys.chacha = 1;
  } else {
    err = B.DeriveAES((char *)session + 0x200, 16, (uint32_t)conn, (uint32_t)((uint64_t)conn >> 32), X.keys.key, X.keys.iv);
  }
  if (err) { x_unlock(); logfmt("cpmap: stream 111 key derivation failed (%d)", err); return -1; }
  int family = *((unsigned char *)session + 0x8d);
  int port = 0, fd = -1;
  err = B.SrvSockOpen(family, 1, 6, C.port, &port, -180224, &fd);
  if (err || fd < 0) { x_unlock(); logfmt("cpmap: stream 111 listener failed (%d)", err); return -1; }
  X.session = session;
  X.listen_fd = fd;
  X.conn_fd = -1;
  X.port = port;
  X.stop = X.first_frame = X.showui_sent = X.waited_note = X.rx_done = 0;
  g_suggested = 0;
  g_suggest_url[0] = 0;
  g_ui_available = 1;
  g_turns_offered = g_turns_failed = 0;
  g_withdrawn_ms = 0;
  g_turns_sent_ms = 0;
  g_last_url[0] = 0;
  if (g_fw_ctx) { B.OpenPort(g_fw_ctx, port, g_fw_type); X.fw_open = 1; }
  else logs("cpmap: WARNING no firewall context recorded yet: port may be blocked");
  CFT streams = get(response, "streams");
  int own = 0;
  if (!is_type(streams, B.ArrayTypeID)) { streams = newarray(); own = 1; }
  CFT sd = newdict();
  if (!streams || !sd) { x_unlock(); stop_stream("no memory"); return -1; }
  set_int(sd, "type", 111);
  set_int(sd, "dataPort", port);
  B.ArrayAppend(streams, sd);
  if (own) { set(response, "streams", streams); B.Release(streams); }
  B.Release(sd);
  X.running = 1;
  if (pthread_create(&X.thread, 0, rx_thread, 0) != 0 || pthread_create(&g_ui, 0, ui_thread, 0) != 0) {
    X.running = 0;
    x_unlock();
    logs("cpmap: thread start failed");
    return -1;
  }
  x_unlock();
  logfmt("cpmap: stream 111 set up: port %d, %s, family %d, firewall type %d", port, X.keys.chacha ? "ChaCha20-Poly1305" : "AES-CTR",
       family, g_fw_type);
  return 0;
}

static const char *const kSetupKeys[] = {"features", "enabledFeatures", "extendedFeatures", "streams", "timingProtocol",
                                         "sessionUUID", "osBuildVersion", "deviceID", "macAddress", 0};

static volatile int g_alive_marked;
static void mark_alive(const char *why) {  // tells boot.sh that Connectivity works with the hook (resets its crash counter)
  if (__atomic_exchange_n(&g_alive_marked, 1, __ATOMIC_ACQ_REL)) return;
  int fd = open(TRIES_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) { if (write(fd, "0\n", 2) != 2) logs("cpmap: could not write the boot counter"); close(fd); }
  logfmt("cpmap: alive (%s): boot fallback counter reset", why);
}

EXPORT int AirPlayReceiverSessionSetup(void *session, CFT request, CFT *out) {
  int on = active();
  int (*orig)(void *, CFT, CFT *) = ORIG(SessionSetup);
  if (!orig) { logs("cpmap: FATAL original AirPlayReceiverSessionSetup not found"); return -1; }
  if (on && C.dump && request) log_keys("SETUP request", request, kSetupKeys);
  int rc = orig(session, request, out);
  if (rc == 0) mark_alive("CarPlay SETUP");
  if (!on || rc != 0 || !out || !*out || !request) return rc;
  CFT resp = *out;
  // enabledFeatures: accept "altScreen" when the iPhone proposes it
  CFT proposed = get(request, "features");
  if (!is_type(proposed, B.ArrayTypeID)) proposed = get(request, "extendedFeatures");
  if (C.enabled_features && array_has_str(proposed, "altScreen")) {
    CFT cur = get(resp, "enabledFeatures");
    CFT ef = is_type(cur, B.ArrayTypeID) ? B.ArrayCopyMutable(0, 0, cur) : newarray();
    if (ef) {
      if (!array_has_str(ef, "altScreen")) append_str(ef, "altScreen");
      if (C.viewareas && array_has_str(proposed, "viewAreas") && !array_has_str(ef, "viewAreas")) append_str(ef, "viewAreas");
      set(resp, "enabledFeatures", ef);
      B.Release(ef);
      logs("cpmap: SETUP: enabledFeatures += altScreen");
    }
  }
  CFT streams = get(request, "streams");
  if (is_type(streams, B.ArrayTypeID)) {
    int n = B.ArrayCount(streams);
    for (int i = 0; i < n; ++i) {
      CFT s = B.ArrayAt(streams, i);
      int e = 0;
      i64 type = is_type(s, B.DictTypeID) ? get_int(s, "type", &e) : 0;
      if (!e && type == 111) start_stream(session, s, resp);
    }
  }
  if (C.dump) log_keys("SETUP response", resp, kSetupKeys);
  return rc;
}

EXPORT void AirPlayReceiverSessionTearDown(void *session, CFT request, int reason, void *flag) {
  int on = active();
  if (on && X.running && session == X.session) {
    int ours = !request;
    CFT streams = request ? get(request, "streams") : 0;
    if (is_type(streams, B.ArrayTypeID)) {
      int n = B.ArrayCount(streams);
      for (int i = 0; i < n; ++i) {
        int e = 0;
        CFT s = B.ArrayAt(streams, i);
        if (is_type(s, B.DictTypeID) && get_int(s, "type", &e) == 111 && !e) ours = 1;
      }
    } else if (request) {
      ours = 1;  // a TEARDOWN without a stream list ends the session
    }
    if (ours) stop_stream(request ? "TEARDOWN" : "session end");
  }
  void (*orig)(void *, CFT, int, void *) = ORIG(SessionTearDown);
  if (orig) orig(session, request, reason, flag);
}

// The iPhone's commands about the cluster display (suggestUI / showUI / ... with our uuid) are answered here: BMW's code
// knows one screen and must never act on them.
EXPORT int AirPlayReceiverSessionPlatformControl(void *session, uint32_t flags, CFT command, CFT qualifier, CFT params,
                                                  CFT *response) {
  int on = active();
  if (on && command) {
    char name[64];
    cstr(command, name, sizeof name);
    static char seen[24][32];
    int known = 0;
    for (int i = 0; i < 24 && seen[i][0]; ++i) known |= !strcmp(seen[i], name);
    if (!known) {
      for (int i = 0; i < 24; ++i) if (!seen[i][0]) { strncpy(seen[i], name, 31); break; }
      logfmt("cpmap: command from the system/iPhone: %s", name);
    }
    char uuid[64] = "";
    if (is_type(params, B.DictTypeID)) cstr(get(params, "uuid"), uuid, sizeof uuid);
    if (is_type(params, B.DictTypeID) && (strstr(name, "UI") || strstr(name, "Screen") || strstr(name, "View"))) {
      static const char *const kUiKeys[] = {"uuid", "displayUUID", "url", "urls", "type", "reason", "viewArea", "uiContext", 0};
      char what[96];
      snprintf(what, sizeof what, "%s params", name);
      log_keys(what, params, kUiKeys);
    }
    // the iPhone's suggestion of cluster UIs (no uuid, a list of instrument-cluster URLs): acknowledged here, answered
    // with showUI by ui_thread; BMW's code has no idea what it is
    if (C.suggest && !strcmp(name, "suggestUI") && is_type(params, B.DictTypeID)) {
      CFT urls = get(params, "urls");
      char first[160] = "";
      int n = is_type(urls, B.ArrayTypeID) ? B.ArrayCount(urls) : 0, turns = 0;
      for (int i = 0; i < n; ++i) {
        char u[160];
        cstr(B.ArrayAt(urls, i), u, sizeof u);
        if (!first[0] && strstr(u, "instrumentcluster")) strcpy(first, u);
        if (C.turns_url[0] && !strcmp(u, C.turns_url)) turns = 1;
      }
      if (n == 0) {
        g_ui_available = 0;
        if (!g_withdrawn_ms) g_withdrawn_ms = now_ms() ? now_ms() : 1;
        logfmt("cpmap: suggestUI with no URLs at %u ms: the iPhone withdrew the cluster map (arrows take over)", now_ms());
        uint32_t ts = g_turns_sent_ms;
        if (ts && !g_turns_failed && !strcmp(g_last_url, C.turns_url) && now_ms() - ts < (uint32_t)C.turns_guard_ms) {
          g_turns_failed = 1;
          logfmt("cpmap: withdrawn %u ms after asking for the turn page: turn page off for this session (map page again)",
                 now_ms() - ts);
        }
        if (response) *response = 0;
        return 0;
      }
      if (first[0]) {
        if (turns != g_turns_offered && C.turns_switch[0])
          logfmt("cpmap: the iPhone %s the turn page (%s)", turns ? "offers" : "no longer offers", C.turns_url);
        g_turns_offered = turns;
        strcpy(g_suggest_url, first);
        g_suggested = 1;
        if (!g_ui_available) logs("cpmap: suggestUI with URLs again: cluster map back");
        g_ui_available = 1;
        g_withdrawn_ms = 0;
        g_ui_seq++;  // the iPhone changed its cluster UI (route start / end): redrawn at its default zoom
        logfmt("cpmap: suggestUI for the cluster (%s) at %u ms: acknowledged, showUI follows", first, now_ms());
        if (response) *response = 0;
        return 0;
      }
    }
    if (uuid[0] && !strcmp(uuid, C.uuid)) {
      logfmt("cpmap: %s for the cluster display: handled here", name);
      if (response) *response = 0;
      return 0;
    }
  }
  int (*orig)(void *, uint32_t, CFT, CFT, CFT, CFT *) = ORIG(PlatformControl);
  return orig ? orig(session, flags, command, qualifier, params, response) : -1;
}

// nothing runs at load time: everything starts with Connectivity's first call
