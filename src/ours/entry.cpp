// libmapplayer.so - the cluster/HUD map player for NBT Evo, started the way st1ng starts its tools:
//     MAP_MODE=<mode> LD_PRELOAD=/fs/sda1/mapproject/libmapplayer.so /bin/cat
// The constructor does the work and ends the process with _exit(); /bin/cat itself never runs.
//
// Modes (MAP_MODE):
//   probe    read-only: loads the libraries the player needs and checks every symbol. Changes nothing.
//   inspect  read-only Screen check (NBT-AAD's --inspect): opens the secondary output, reads it, closes it.
//   play     NBT-AAD's player in its standalone trial mode: listens on 127.0.0.1:34980 for H.264 and shows it in the
//            cluster/HUD map window. Stops by itself after 65 s (or on SIGTERM), always running the factory cleanup.
//   send     feeds a prepared ACP1 file (MAP_FILE) to the player, paced in real time.
//   cleanup  NBT-AAD's --cleanup-renderer for a dead player PID (MAP_ARG).
// The player code is NBT-AAD's (src/aad, unchanged); this file only starts it.
#include "qnx65.h"

int aad_player_main(int argc, char **argv);  // NBT-AAD player.cpp main(), renamed at compile time (C++ linkage)
namespace aa_cluster {
struct SupervisorPaths;
// The supervisor is not built (it needs a full C++ library); /fs/sda1/mapproject/run.sh does its checks instead.
int supervise_player(const char *, const char *, const SupervisorPaths &) {
  printf("MAP_SUPERVISOR_NOT_BUILT use run.sh\n");
  return 2;
}
}  // namespace aa_cluster

static void say(const char *tag, const char *a, const char *b = "") {
  printf("%s %s %s\n", tag, a, b);
  fflush(0);
}

// ---- probe ------------------------------------------------------------------------------------------------------------
static int probe() {
  struct Lib { const char *path; const char *const *syms; };
  static const char *const kStrm[] = {"strm_dict_new", "strm_dict_set", "strm_dict_destroy", 0};
  static const char *const kMm[] = {"mmr_connect", "mmr_disconnect", "mmr_context_create", "mmr_context_open",
                                    "mmr_context_destroy", "mmr_context_parameters", "mmr_output_attach",
                                    "mmr_output_parameters", "mmr_input_attach", "mmr_input_parameters",
                                    "mmr_speed_set", "mmr_play", "mmr_stop", 0};
  static const char *const kScreen[] = {
      "screen_create_context", "screen_destroy_context", "screen_get_context_property_iv",
      "screen_get_context_property_pv", "screen_get_display_property_iv", "screen_create_window",
      "screen_destroy_window", "screen_create_window_group", "screen_create_window_buffers",
      "screen_set_window_property_iv", "screen_set_window_property_pv", "screen_set_window_property_cv",
      "screen_get_window_property_iv", "screen_get_window_property_cv", "screen_get_window_property_pv",
      "screen_post_window", "screen_flush_context", "screen_create_event", "screen_destroy_event",
      "screen_get_event", "screen_get_event_property_iv", "screen_get_event_property_pv", "screen_create_pixmap",
      "screen_destroy_pixmap", "screen_set_pixmap_property_iv", "screen_create_pixmap_buffer",
      "screen_get_pixmap_property_pv", "screen_get_buffer_property_iv", "screen_get_buffer_property_pv",
      "screen_read_window", 0};
  static const char *const kSock[] = {"socket", "connect", "bind", "listen", "accept", "getsockname", "send",
                                      "recv", "sendto", "getsockopt", "setsockopt", 0};
  static const char *const kLibc[] = {"name_open", "name_close", "MsgSendvs_r", "TimerTimeout", "clock_gettime",
                                      "pthread_create", "pthread_cond_timedwait", "poll", "__get_errno_ptr", 0};
  const Lib libs[] = {{"/opt/conn/lib/carplay/libstrm.so.1", kStrm},
                      {"/opt/conn/lib/carplay/libmmrndclient.so.1", kMm},
                      {"libscreen.so.1", kScreen},
                      {"libsocket.so.3", kSock},
                      {"libc.so.3", kLibc}};
  int missing = 0;
  for (unsigned i = 0; i < sizeof libs / sizeof libs[0]; ++i) {
    void *h = dlopen(libs[i].path, RTLD_NOW | (i == 0 ? RTLD_GLOBAL : 0));
    if (!h) {
      const char *e = dlerror();
      say("MAP_PROBE_LIB_MISSING", libs[i].path, e ? e : "");
      ++missing;
      continue;
    }
    unsigned found = 0, total = 0;
    for (const char *const *s = libs[i].syms; *s; ++s, ++total) {
      if (dlsym(h, *s)) ++found;
      else { say("MAP_PROBE_SYMBOL_MISSING", libs[i].path, *s); ++missing; }
    }
    printf("MAP_PROBE_LIB_OK %s symbols=%u/%u\n", libs[i].path, found, total);
  }
  printf("MAP_PROBE_DONE missing=%d\n", missing);
  fflush(0);
  return missing ? 1 : 0;
}

// ---- send: ACP1 file -> player ----------------------------------------------------------------------------------------
static uint32_t be32(const uint8_t *b) { return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3]; }
static uint32_t now_ms() {
  struct timespec t = {0, 0};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint32_t(t.tv_sec) * 1000u + uint32_t(t.tv_nsec / 1000000);
}
static bool send_all(int fd, const uint8_t *p, unsigned n) {
  while (n) {
    ssize_t r = send(fd, p, n, 0);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    p += r;
    n -= unsigned(r);
  }
  return true;
}
static int sender() {
  const char *path = getenv("MAP_FILE");
  int file = path ? open(path, O_RDONLY) : -1;
  if (file < 0) { say("MAP_SEND_FAILED", "no MAP_FILE", path ? path : ""); return 2; }
  int fd = -1;
  struct { uint8_t len, family; uint16_t port; uint32_t ip; uint8_t zero[8]; } a = {16, 2, 0, 0x0100007f, {0}};
  a.port = uint16_t((34980 >> 8) | ((34980 & 255) << 8));
  uint32_t until = now_ms() + 15000;  // the player may still be starting
  while (fd < 0 && int32_t(now_ms() - until) < 0) {
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0 && connect(fd, (const struct sockaddr *)&a, sizeof a) == 0) break;
    if (fd >= 0) close(fd);
    fd = -1;
    usleep(200000);
  }
  if (fd < 0) { say("MAP_SEND_FAILED", "player not listening on 127.0.0.1:34980"); close(file); return 3; }
  uint8_t hello[8];
  unsigned got = 0;
  while (got < 8) {
    ssize_t r = recv(fd, hello + got, 8 - got, 0);
    if (r <= 0) { say("MAP_SEND_FAILED", "no hello"); close(fd); close(file); return 4; }
    got += unsigned(r);
  }
  static uint8_t buf[512 * 1024 + 24];
  unsigned packets = 0;
  uint64_t first_pts = 0;
  uint32_t start = now_ms();
  bool have_first = false, ok = true;
  for (;;) {
    ssize_t r = read(file, buf, 24);
    if (r == 0) break;
    if (r != 24 || be32(buf) != 0x41435031) { say("MAP_SEND_FAILED", "bad file header"); ok = false; break; }
    unsigned len = be32(buf + 12);
    if (len > 512 * 1024) { say("MAP_SEND_FAILED", "payload too big"); ok = false; break; }
    unsigned have = 0;
    while (have < len) {
      ssize_t n = read(file, buf + 24 + have, len - have);
      if (n <= 0) break;
      have += unsigned(n);
    }
    if (have != len) { say("MAP_SEND_FAILED", "truncated file"); ok = false; break; }
    uint64_t pts = (uint64_t(be32(buf + 16)) << 32) | be32(buf + 20);
    if (be32(buf + 4) == 2) {  // pace video by its timestamp (microseconds)
      if (!have_first) { first_pts = pts; have_first = true; start = now_ms(); }
      uint32_t due = start + uint32_t((pts - first_pts) / 1000);
      int32_t wait = int32_t(due - now_ms());
      if (wait > 0) usleep(unsigned(wait > 1000 ? 1000 : wait) * 1000);
    }
    if (!send_all(fd, buf, 24 + len)) { say("MAP_SEND_FAILED", "player closed the connection"); ok = false; break; }
    if (++packets % 50 == 0) { printf("MAP_SEND packets=%u\n", packets); fflush(0); }
  }
  printf("MAP_SEND_DONE packets=%u ok=%d\n", packets, int(ok));
  fflush(0);
  usleep(300000);
  close(fd);
  close(file);
  return ok ? 0 : 1;
}

__attribute__((constructor)) static void map_entry() {
  const char *mode = getenv("MAP_MODE");
  int rc = 2;
  if (!mode) {
    say("MAP_NO_MODE", "set MAP_MODE=probe|inspect|play|send|cleanup");
  } else if (!strcmp(mode, "probe")) {
    rc = probe();
  } else if (!strcmp(mode, "inspect")) {
    static char a0[] = "mapplayer", a1[] = "--inspect";
    char *argv[] = {a0, a1, 0};
    rc = aad_player_main(2, argv);
  } else if (!strcmp(mode, "play")) {
    static char a0[] = "mapplayer";
    char *argv[] = {a0, 0};
    rc = aad_player_main(1, argv);
  } else if (!strcmp(mode, "service")) {  // no 65 s limit: serves one stream, then exits (mapsvc.sh restarts it)
    static char a0[] = "mapplayer", a1[] = "--service";
    char *argv[] = {a0, a1, 0};
    rc = aad_player_main(2, argv);
  } else if (!strcmp(mode, "send")) {
    rc = sender();
  } else if (!strcmp(mode, "cleanup")) {
    static char a0[] = "mapplayer", a1[] = "--cleanup-renderer";
    char *arg = getenv("MAP_ARG");
    char *argv[] = {a0, a1, arg, 0};
    rc = arg ? aad_player_main(3, argv) : 2;
  } else {
    say("MAP_UNKNOWN_MODE", mode);
  }
  printf("MAP_EXIT mode=%s status=%d\n", mode ? mode : "-", rc);
  fflush(0);
  _exit(rc);
}
