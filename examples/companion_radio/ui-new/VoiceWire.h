#pragma once

// VE3 voice protocol (dz0ny) wire helpers. No Arduino dependencies, so they
// can be compiled and tested on a host.
//
// Data packet:   [0x56][sid:4][index:1][codec2 data...]
// Fetch request: [0x72][sid:4][flags:1][requesterKey6:6][count:1][indices...]
//
// The session id travels big-endian, as in dz0ny's spec and app
// (meshcore-sar docs/voice-mode-technical.md). Meck builds before this
// wrote it little-endian. So that both still match, a sender picks an id
// whose bytes read the same either way (voiceMakeSid), and a receiver
// accepts both byte orders.

#include <stdint.h>
#include <string.h>

#define VOICE_FETCH_HDR_SIZE     13    // magic + sid(4) + flags + key6 + count
#define VOICE_FETCH_FLAG_MISSING 0x01  // flags bit 0: only the listed indices
#define VOICE_MAX_SESSION_PKTS   16    // receivedBitmap is 16 bits

static inline void voiceWriteSid(uint8_t* p, uint32_t sid) {
  p[0] = (uint8_t)(sid >> 24);
  p[1] = (uint8_t)(sid >> 16);
  p[2] = (uint8_t)(sid >> 8);
  p[3] = (uint8_t)sid;
}

static inline uint32_t voiceReadSid(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

// Session id from 16 random bits, bytes [a, b, b, a]: the same value read
// big- or little-endian. Never 0 (Meck uses 0 for "no session").
static inline uint32_t voiceMakeSid(uint16_t rnd) {
  if (rnd == 0) rnd = 1;
  uint32_t a = rnd >> 8, b = rnd & 0xFF;
  return (a << 24) | (b << 16) | (b << 8) | a;
}

// Write sid little-endian (how Meck builds before this wrote it).
static inline void voiceWriteSidLE(uint8_t* p, uint32_t sid) {
  p[0] = (uint8_t)sid;
  p[1] = (uint8_t)(sid >> 8);
  p[2] = (uint8_t)(sid >> 16);
  p[3] = (uint8_t)(sid >> 24);
}

// True if the 4 bytes at p name session sid, in either byte order.
static inline bool voiceSidMatches(const uint8_t* p, uint32_t sid) {
  uint32_t le = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  return voiceReadSid(p) == sid || le == sid;
}

// Build a fetch request for the packets of 0..total-1 not set in haveMask.
// sidLE writes the id little-endian, for a sender whose packets came that
// way (an older Meck build). Returns the request length, or 0 if nothing
// is missing or it doesn't fit.
static inline int voiceBuildFetch(uint8_t* buf, int bufLen, uint32_t sid, bool sidLE,
                                  const uint8_t* requesterKey6,
                                  uint16_t haveMask, uint8_t total) {
  if (total == 0 || total > VOICE_MAX_SESSION_PKTS) return 0;
  if (bufLen < VOICE_FETCH_HDR_SIZE + total) return 0;
  uint8_t n = 0;
  for (uint8_t i = 0; i < total; i++) {
    if (!(haveMask & (1u << i))) buf[VOICE_FETCH_HDR_SIZE + n++] = i;
  }
  if (n == 0) return 0;
  buf[0] = 0x72;
  if (sidLE) voiceWriteSidLE(&buf[1], sid);
  else voiceWriteSid(&buf[1], sid);
  buf[5] = VOICE_FETCH_FLAG_MISSING;
  memcpy(&buf[6], requesterKey6, 6);
  buf[12] = n;
  return VOICE_FETCH_HDR_SIZE + n;
}

// Which of packets 0..total-1 a fetch request asks for, as a bit mask.
// Without the missing flag, or with a list that doesn't parse, it asks for
// all of them (what Meck served before this).
static inline uint16_t voiceFetchWantMask(const uint8_t* p, int len, uint8_t total) {
  if (total > VOICE_MAX_SESSION_PKTS) total = VOICE_MAX_SESSION_PKTS;
  uint16_t all = (total >= 16) ? 0xFFFF : (uint16_t)((1u << total) - 1);
  if (len < VOICE_FETCH_HDR_SIZE || !(p[5] & VOICE_FETCH_FLAG_MISSING)) return all;
  uint8_t n = p[12];
  if (n == 0 || len != VOICE_FETCH_HDR_SIZE + n) return all;
  uint16_t mask = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t idx = p[VOICE_FETCH_HDR_SIZE + i];
    if (idx < total) mask |= (uint16_t)(1u << idx);
  }
  return mask;
}
