// rx111 - receiver for the CarPlay instrument-cluster video stream (AirPlay stream type 111, "altScreen").
// Wire format, as BMW's own main-screen receiver (AirPlayReceiverSessionScreen_ProcessFrames in libconn_carplay.so,
// AirPlay 280.33.8) handles stream 110:
//   each record = 128-byte header + body
//     header[0..3]   body size, little-endian uint32
//     header[4]      opcode: 0 = video access unit (AVCC: length-prefixed NAL units), encrypted
//                            1 = codec configuration (avcC), plaintext; width/height as float32 at header[16]/[20]
//                            2, 4, 5 = ignored
//     header[8..15]  sender timestamp
//   encryption of opcode-0 bodies, one of:
//     AES-128-CTR: one continuous keystream over all video bodies (key/IV: AirPlay_DeriveAESKeySHA512ForScreen)
//     ChaCha20-Poly1305 (pair-verified sessions): key from PairingSessionDeriveKey("DataStream-Salt<connID>",
//       "DataStream-Output-Encryption-Key"); AAD = the whole 128-byte header; the last 16 body bytes are the tag;
//       64-bit nonce = little-endian counter starting at 0, +1 per video record.
// Output: H.264 Annex-B access units to the map player on 127.0.0.1:34980 (ACP1: Reset / Video / Stop).
// The stream is always read to the end, whatever happens to the player: the iPhone must never be stalled.
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  int chacha;          // 0 = AES-128-CTR, 1 = ChaCha20-Poly1305
  uint8_t key[32];     // AES uses the first 16 bytes
  uint8_t iv[16];      // AES only
} rx111_keys;

// Crypto primitives are borrowed from the host process (BMW's libconn_carplay.so); host tests plug in OpenSSL.
typedef struct {
  int (*ctr_init)(void *ctx, const uint8_t key[16], const uint8_t nonce[16]);
  int (*ctr_update)(void *ctx, const void *src, size_t len, void *dst);
  void (*ctr_final)(void *ctx);
  // In-place AEAD open: returns the plaintext length (len - 16) or -1 when the tag does not verify.
  long (*chacha_open)(const uint8_t key[32], const uint8_t nonce[8], const uint8_t *aad, size_t aad_len, uint8_t *buf,
                      size_t len);
  void (*log)(const char *line);
  uint32_t (*now_ms)(void);
} rx111_env;

typedef struct {
  uint32_t records, frames, idr, configs, ignored, bytes, player_packets, player_failures, auth_failures;
  int last_error;
} rx111_stats;

enum { RX111_ERR_HEADER = -1, RX111_ERR_SIZE = -2, RX111_ERR_CONFIG = -3, RX111_ERR_NAL = -4, RX111_ERR_CRYPTO = -6 };

// The sink receives complete Annex-B access units (SPS/PPS are inserted before every IDR). Returns 0 or -1.
typedef int (*rx111_sink)(void *user, int kind, const uint8_t *au, size_t len, uint64_t pts);  // 1 reset, 2 video, 3 stop

// Runs on an accepted socket until the peer closes, *stop is set, or the stream is unreadable. Call from its own thread.
int rx111_run(int fd, const rx111_keys *keys, const rx111_env *env, rx111_sink sink, void *user, volatile int *stop,
              rx111_stats *stats);

// Default sink: the map player over 127.0.0.1:34980. A failed player is retried at a later IDR (at most every 3 s).
typedef struct { int fd; uint32_t epoch; int failed; } rx111_player;
int rx111_player_sink(void *user, int kind, const uint8_t *au, size_t len, uint64_t pts);
void rx111_player_close(rx111_player *p);

#ifdef __cplusplus
}
#endif
