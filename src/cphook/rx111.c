// rx111.c - see rx111.h. Plain C; builds freestanding for the car (qnx65.h) and with libc for host tests (RX111_HOST).
#include "rx111.h"
#ifdef RX111_HOST
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#else
#include "qnx65.h"
#endif

enum { HDR = 128, MAX_BODY = 4 * 1024 * 1024, MAX_PS = 512, PLAYER_PORT = 34980, RETRY_MS = 3000 };

static void say(const rx111_env *env, const char *fmt, unsigned a, unsigned b, unsigned c) {
  if (!env || !env->log) return;
  char line[200];
  snprintf(line, sizeof line, fmt, a, b, c);
  env->log(line);
}

static int g_last_errno;
// Works on blocking and non-blocking sockets (the listener from BMW's ServerSocketOpen is non-blocking, and the accepted
// connection inherits that: visit 2 showed "stream ended, 0 records" because EWOULDBLOCK was taken for a close).
static int read_full(int fd, uint8_t *p, size_t n, volatile int *stop) {
  size_t got = 0;
  while (got < n) {
    if (stop && *stop) return -1;
    ssize_t r = recv(fd, p + got, n - got, 0);
    if (r < 0 && errno == EINTR) continue;
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      struct pollfd w = {fd, POLLIN, 0};
      poll(&w, 1, 500);
      continue;
    }
    if (r < 0) { g_last_errno = errno; return -1; }
    if (r == 0) return got == 0 ? 0 : -1;  // 0: the peer closed between records
    got += (size_t)r;
  }
  return 1;
}

static uint32_t le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
// IEEE-754 single -> unsigned integer without floating point (the car's libc has no soft-float helpers)
static unsigned f32_to_u(uint32_t b) {
  int e = (int)((b >> 23) & 255) - 127;
  if ((b >> 31) || e < 0) return 0;
  if (e > 30) return ~0u;
  uint32_t m = (b & 0x7fffff) | 0x800000;
  return e >= 23 ? m << (e - 23) : m >> (23 - e);
}
static uint64_t le64(const uint8_t *b) { return (uint64_t)le32(b) | (uint64_t)le32(b + 4) << 32; }

typedef struct { uint8_t ps[MAX_PS * 2 + 64]; size_t ps_len; unsigned nal_len; int have; } config_t;

static int parse_avcc(const uint8_t *b, size_t n, config_t *c) {
  if (n < 7 || b[0] != 1) return -1;
  unsigned lsz = (b[4] & 3) + 1;
  if (lsz == 3) return -1;
  size_t pos = 5, out = 0;
  for (int pass = 0; pass < 2; ++pass) {  // SPS, then PPS
    if (pos >= n) return -1;
    unsigned count = pass == 0 ? (b[pos] & 31) : b[pos];
    pos++;
    for (unsigned i = 0; i < count; ++i) {
      if (pos + 2 > n) return -1;
      unsigned len = (unsigned)b[pos] << 8 | b[pos + 1];
      pos += 2;
      if (pos + len > n || out + 4 + len > sizeof c->ps) return -1;
      c->ps[out] = 0; c->ps[out + 1] = 0; c->ps[out + 2] = 0; c->ps[out + 3] = 1;
      memcpy(c->ps + out + 4, b + pos, len);
      out += 4 + len;
      pos += len;
    }
  }
  if (!out) return -1;
  c->ps_len = out;
  c->nal_len = lsz;
  c->have = 1;
  return 0;
}

// AVCC access unit -> Annex-B. *flags: 1 = IDR (NAL 5), 2 = recovery point (SEI NAL 6, payload 6), 4 = SPS/PPS inside.
// Parameter sets are put in front for every start point (IDR, recovery point, or want_ps). types: NAL types, for the log.
static long to_annexb(const uint8_t *b, size_t n, const config_t *c, uint8_t *out, size_t cap, int *flags, int want_ps,
                      char *types, size_t types_cap) {
  size_t pos = 0, o = 0, t = 0;
  *flags = 0;
  if (types && types_cap) types[0] = 0;
  for (size_t p = 0; p + c->nal_len <= n;) {
    uint32_t len = 0;
    for (unsigned i = 0; i < c->nal_len; ++i) len = len << 8 | b[p + i];
    p += c->nal_len;
    if (len == 0 || p + len > n) return -1;
    unsigned nt = b[p] & 31;
    if (nt == 5) *flags |= 1;
    if (nt == 6 && len > 1 && b[p + 1] == 6) *flags |= 2;
    if (nt == 7 || nt == 8) *flags |= 4;
    if (types && t + 4 < types_cap) t += (size_t)snprintf(types + t, types_cap - t, "%s%u", t ? "," : "", nt);
    p += len;
  }
  if (((*flags & 3) || want_ps) && !(*flags & 4)) {
    if (c->ps_len > cap) return -1;
    memcpy(out, c->ps, c->ps_len);
    o = c->ps_len;
  }
  while (pos + c->nal_len <= n) {
    uint32_t len = 0;
    for (unsigned i = 0; i < c->nal_len; ++i) len = len << 8 | b[pos + i];
    pos += c->nal_len;
    if (o + 4 + len > cap) return -1;
    out[o] = 0; out[o + 1] = 0; out[o + 2] = 0; out[o + 3] = 1;
    memcpy(out + o + 4, b + pos, len);
    o += 4 + len;
    pos += len;
  }
  return pos == n ? (long)o : -1;
}

int rx111_run(int fd, const rx111_keys *keys, const rx111_env *env, rx111_sink sink, void *user, volatile int *stop,
              rx111_stats *st) {
  static uint8_t hdr[HDR];
  static uint64_t ctx_store[256];  // the host library's AES-CTR context: generously sized, 8-byte aligned
  static config_t cfg;
  uint8_t nonce[8] = {0};
  uint8_t *body = (uint8_t *)malloc(MAX_BODY), *annexb = (uint8_t *)malloc(MAX_BODY + sizeof cfg.ps);
  int rc = 0, ctr = 0, started = 0, after_cfg = 0, type_logs = 0;
  uint32_t last_try = 0;
  memset(st, 0, sizeof *st);
  memset(&cfg, 0, sizeof cfg);
  if (!body || !annexb) { rc = RX111_ERR_SIZE; goto out; }
  if (!keys->chacha) {
    if (env->ctr_init(ctx_store, keys->key, keys->iv) != 0) { rc = RX111_ERR_CRYPTO; goto out; }
    ctr = 1;
  }
  say(env, "rx111: stream open, chacha=%u", (unsigned)keys->chacha, 0, 0);
  for (;;) {
    int r = read_full(fd, hdr, HDR, stop);
    if (r == 0) break;
    if (r < 0) { say(env, "rx111: read error (errno %u) after %u records", (unsigned)g_last_errno, st->records, 0); rc = RX111_ERR_HEADER; break; }
    uint32_t size = le32(hdr);
    unsigned op = hdr[4];
    uint64_t pts = le64(hdr + 8);
    if (size > MAX_BODY) { rc = RX111_ERR_SIZE; break; }
    if (size && read_full(fd, body, size, stop) != 1) { rc = RX111_ERR_HEADER; break; }
    st->records++;
    st->bytes += size;
    {  // diagnostics: the first record of each kind, and a summary every 300 records
      static uint8_t seen[32];
      if (!(seen[op & 255 ? (op & 255) >> 3 : 0] & (1u << (op & 7)))) {
        seen[(op & 255) >> 3] |= (uint8_t)(1u << (op & 7));
        say(env, "rx111: first record of type %u (%u bytes)", op, size, 0);
        if (op == 1) say(env, "rx111: codec config announces %u x %u", f32_to_u(le32(hdr + 16)), f32_to_u(le32(hdr + 20)), 0);
      }
      if (st->records % 300 == 0) say(env, "rx111: %u records, %u frames, %u ignored", st->records, st->frames, st->ignored);
    }
    if (op == 1) {
      if (parse_avcc(body, size, &cfg) != 0) { st->ignored++; say(env, "rx111: unreadable codec config (%u bytes)", size, 0, 0); continue; }
      st->configs++;
      after_cfg = 1;
      say(env, "rx111: codec config: NAL length %u, parameter sets %u bytes", cfg.nal_len, (unsigned)cfg.ps_len, 0);
      continue;
    }
    if (op != 0) { st->ignored++; continue; }
    size_t plain = size;
    if (keys->chacha) {
      if (size < 16) { st->ignored++; continue; }
      long n = env->chacha_open(keys->key, nonce, hdr, HDR, body, size);
      for (int i = 0; i < 8 && ++nonce[i] == 0; ++i) {}  // the counter advances per video record, as BMW's receiver does
      if (n < 0) { st->auth_failures++; if (st->auth_failures <= 3) say(env, "rx111: frame %u failed authentication", st->records, 0, 0); continue; }
      plain = (size_t)n;
    } else {
      env->ctr_update(ctx_store, body, size, body);  // one continuous keystream over every video body
    }
    if (!cfg.have) { st->ignored++; continue; }
    int fl = 0;
    char types[64];
    long n = to_annexb(body, plain, &cfg, annexb, MAX_BODY + sizeof cfg.ps, &fl, after_cfg, types, sizeof types);
    if (n < 0) { st->ignored++; continue; }
    st->frames++;
    int idr = fl & 1, key = (fl & 3) || after_cfg;
    st->idr += idr;
    if ((st->frames <= 6 || after_cfg) && type_logs < 16) {
      type_logs++;
      say(env, st->frames <= 6 ? "rx111: frame %u NAL types follow (flags %u)" : "rx111: frame %u after a codec config (flags %u)",
          st->frames, (unsigned)fl, 0);
      if (env->log) { char line[96]; snprintf(line, sizeof line, "rx111:   types %s, %u bytes", types, (unsigned)plain); env->log(line); }
    }
    after_cfg = 0;
    if (!started) {
      if (!key) continue;  // the decoder starts at an IDR, a recovery point, or the first frame after a codec config
      uint32_t now = env->now_ms ? env->now_ms() : 0;
      if (st->player_failures && env->now_ms && now - last_try < RETRY_MS) continue;
      last_try = now;
      if (sink(user, 1, 0, 0, 0) != 0) { st->player_failures++; continue; }
      started = 1;
      say(env, "rx111: map player connected at frame %u", st->frames, 0, 0);
    }
    if (sink(user, 2, annexb, (size_t)n, pts) != 0) {
      st->player_failures++;
      started = 0;  // keep reading the stream; try the player again at a later IDR
      say(env, "rx111: map player gone at frame %u (stream still read)", st->frames, 0, 0);
      continue;
    }
    st->player_packets++;
    if (st->frames == 1 || st->frames % 600 == 0)
      say(env, "rx111: frames %u (IDR %u), last %u bytes", st->frames, st->idr, (unsigned)n);
  }
out:
  if (started) sink(user, 3, 0, 0, 0);
  if (ctr && env->ctr_final) env->ctr_final(ctx_store);
  free(body);
  free(annexb);
  st->last_error = rc;
  say(env, "rx111: stream ended: records %u, frames %u, error %u", st->records, st->frames, (unsigned)-rc);
  return rc;
}

// ---- the map player sink (ACP1 over loopback) ----------------------------------------------------------------------------
static void put32(uint8_t *b, uint32_t v) { b[0] = v >> 24; b[1] = v >> 16; b[2] = v >> 8; b[3] = v; }
static int send_all(int fd, const uint8_t *p, size_t n) {
  while (n) {
    ssize_t r = send(fd, p, n, 0);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return -1;
    p += r;
    n -= (size_t)r;
  }
  return 0;
}
static int player_connect(rx111_player *p) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
#ifdef RX111_HOST
  struct sockaddr_in in;
  memset(&in, 0, sizeof in);
  in.sin_family = AF_INET;
  in.sin_port = htons(PLAYER_PORT);
  in.sin_addr.s_addr = htonl(0x7f000001);
  if (connect(fd, (struct sockaddr *)&in, sizeof in) != 0) { close(fd); return -1; }
#else
  struct { uint8_t len, family; uint16_t port; uint32_t ip; uint8_t zero[8]; } a;
  memset(&a, 0, sizeof a);
  a.len = 16; a.family = 2; a.port = (uint16_t)((PLAYER_PORT >> 8) | ((PLAYER_PORT & 255) << 8)); a.ip = 0x0100007f;
  if (connect(fd, (const struct sockaddr *)&a, sizeof a) != 0) { close(fd); return -1; }
#endif
  uint8_t hello[8];
  size_t got = 0;
  while (got < 8) {
    ssize_t r = recv(fd, hello + got, 8 - got, 0);
    if (r <= 0) { close(fd); return -1; }
    got += (size_t)r;
  }
  p->fd = fd;
  return 0;
}
int rx111_player_sink(void *user, int kind, const uint8_t *au, size_t len, uint64_t pts) {
  rx111_player *p = (rx111_player *)user;
  if (kind == 1) {  // a (re)start: drop a dead connection and connect afresh
    if (p->fd >= 0 && p->failed) rx111_player_close(p);
    p->failed = 0;
  }
  if (p->failed) return -1;
  if (p->fd < 0 && player_connect(p) != 0) { p->failed = 1; return -1; }
  uint8_t h[24];
  if (kind == 1) p->epoch++;
  put32(h, 0x41435031); put32(h + 4, (uint32_t)kind); put32(h + 8, p->epoch); put32(h + 12, (uint32_t)len);
  put32(h + 16, (uint32_t)(pts >> 32)); put32(h + 20, (uint32_t)pts);
  if (send_all(p->fd, h, 24) != 0 || (len && send_all(p->fd, au, len) != 0)) { p->failed = 1; return -1; }
  return 0;
}
void rx111_player_close(rx111_player *p) {
  if (p->fd >= 0) close(p->fd);
  p->fd = -1;
}
