#pragma once
#include <stdint.h>
#include <math.h>
#include "LoRaFishRockArt.h"

// Pet Rock (557): a rooted Land creature for e-ink screens. It sits where it is put, with googly
// eyes whose pupils hang down, wobbles now and then (leaning one way and back while the pupils
// swing the other way), turns slowly round once at three points of the day, and closes its eyes
// when asleep. Drawn from the approved mock-ups (December 2026): the body and its marks come from
// LoRaFishRockArt.h (24 turn angles per stage); the tilt, eyes, lids and the elder's moss blades
// are worked out here. No heap; the only state is the home rock's turn schedule.
namespace LoRaFishRock {

struct Stage { float W, H, eyeR, eyeAlpha, eyeT, depth; };
static const Stage stages[4] = {
  {14.f, 10.f, 2.9f, 0.62f, 0.55f, 0.80f},   // PEBBLE
  {20.f, 14.f, 3.4f, 0.55f, 0.57f, 0.78f},   // STONE
  {28.f, 19.f, 4.1f, 0.50f, 0.58f, 0.75f},   // ADULT
  {31.f, 22.f, 4.3f, 0.47f, 0.55f, 0.75f},   // ELDER
};
static const float kPi = 3.14159265f;

inline float profile(float t) {           // half-width fraction at height t (0 bottom, 1 top)
  const float k = 0.40f;
  if (t >= k) { const float q = (t - k) / (1 - k); const float r = 1 - q * q; return r > 0 ? sqrtf(r) : 0.f; }
  const float q = (k - t) / k;
  const float r = 1 - 0.75f * q * q;
  return r > 0 ? sqrtf(r) : 0.f;
}
inline float radius(float a, float depth) { // the rock's lumpy outline around its vertical axis
  const float s = sinf(a), c = cosf(a);
  const float e = depth / sqrtf(depth * depth * s * s + c * c);
  return e * (1 + 0.05f * cosf(2 * a + 0.6f) + 0.03f * cosf(3 * a + 2.1f));
}

// The colour of each part, worked out by the caller from the pet's colours and the screen.
template<class Colour> struct Colours { Colour body, speckle, moss, shine, ink, paper, lid; };

// What to draw at this moment: turn angle (0..23), lean in degrees, pupil directions.
struct Pose { uint8_t step; float tilt; float pl[2], pr[2]; };

// One wobble, from the mock-up animation: lean right, back through upright, lean left, settle.
// Lean in degrees and the two pupil directions (x100; +y is down).
struct Key { int8_t tilt, plx, ply, prx, pry; };
static const Key wobbleKeys[] = {
  {5, -40, 90, -20, 100}, {11, -80, 60, -50, 85}, {5, -60, 80, -80, 60}, {0, 20, 100, -50, 85},
  {-5, 50, 85, 30, 95}, {-11, 80, 60, 60, 80}, {-5, 60, 80, 80, 60}, {0, 0, 100, 40, 90},
  {3, -30, 95, 10, 100}, {0, 35, 100, -25, 100}};
static const uint8_t wobbleKeyCount = sizeof(wobbleKeys) / sizeof(wobbleKeys[0]);
static const uint32_t wobbleKeyMs = 160;      // one wobble takes about 1.6 seconds
static const uint32_t wobbleCycleMs = 100000; // about one wobble every 100 seconds
static const uint32_t spinStepMs = 200;       // one turn: 24 steps, 4.8 seconds

inline uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dUL; x ^= x >> 15; x *= 0x846ca68bUL; return x ^ (x >> 16); }

// The home rock turns at three points of its day: a quarter, half and three quarters of the way
// from the Wake hour to the Sleep hour. A turn that falls while the rock is not being drawn plays
// the next time it is drawn awake (so also once soon after start-up, if a point has passed today).
struct Turn { int32_t doneKey = -1; uint32_t start = 0; bool active = false; };
inline Turn& homeTurn() { static Turn t; return t; }
inline void tickHome(uint32_t now, int minuteOfDay, int32_t day, uint8_t wakeHour, uint8_t sleepHour) {
  Turn& t = homeTurn();
  if (t.active && now - t.start >= (uint32_t)LoRaFishRockArt::steps * spinStepMs) t.active = false;
  const int wake = wakeHour * 60;
  int span = ((int)sleepHour * 60 - wake + 1440) % 1440;
  if (span == 0) span = 1440;
  const int into = ((minuteOfDay - wake) % 1440 + 1440) % 1440;
  if (into >= span) return;
  const int passed = into * 4 / span;   // quarter points passed since Wake: 0..3
  if (passed == 0) return;
  const int32_t key = day * 4 + passed;
  if (key != t.doneKey) {
    t.doneKey = key;
    if (!t.active) { t.active = true; t.start = now; }
  }
}

inline Pose poseAt(uint32_t now, bool home, bool asleep) {
  Pose p = {0, 0.f, {0.35f, 1.f}, {-0.25f, 1.f}};   // at rest the pupils hang to the bottom
  if (asleep) return p;
  const Turn& t = homeTurn();
  if (home && t.active) {
    const uint32_t step = (now - t.start) / spinStepMs;
    if (step < LoRaFishRockArt::steps) {
      p.step = (uint8_t)step;
      p.pl[0] = 0.2f; p.pr[0] = -0.2f;
      return p;
    }
  }
  const uint32_t clock = home ? now : now + 37000U;   // a visiting rock wobbles at other times
  const uint32_t cycle = clock / wobbleCycleMs;
  const uint32_t length = wobbleKeyCount * wobbleKeyMs;
  const uint32_t at = mix(cycle * 2U + (home ? 0U : 1U)) % (wobbleCycleMs - length);
  const uint32_t within = clock % wobbleCycleMs;
  if (within >= at && within < at + length) {
    const Key& k = wobbleKeys[(within - at) / wobbleKeyMs];
    p.tilt = k.tilt;
    p.pl[0] = k.plx / 100.f; p.pl[1] = k.ply / 100.f;
    p.pr[0] = k.prx / 100.f; p.pr[1] = k.pry / 100.f;
  }
  return p;
}

// Draws the rock centred on x, with its lowest pixel on row y+7 (y is the rooted row the plants
// use). It always faces the viewer.
template<class Display, class Colour>
inline void draw(Display& d, int x, int y, uint8_t stage, const Pose& p, bool asleep, const Colours<Colour>& c) {
  const unsigned s = stage > 3 ? 3 : stage;
  const Stage& st = stages[s];
  const int half = LoRaFishRockArt::half[s], rows = LoRaFishRockArt::rows[s], cols = half * 2;
  const uint8_t* frame = LoRaFishRockArt::frames[s] + (unsigned)(p.step % LoRaFishRockArt::steps) * LoRaFishRockArt::frameBytes[s];
  const float tilt = p.tilt * kPi / 180.f, cs = cosf(tilt), sn = sinf(tilt);
  const float spin = (p.step % LoRaFishRockArt::steps) * 2 * kPi / LoRaFishRockArt::steps;
  // Body pixels around the pivot (the bottom of the rock's axis): X across, Y down (Y < 0 above).
  auto code = [&](int X, int Y) -> uint8_t {
    const float dx = X + 0.5f, dy = -(Y + 0.5f);
    const float u = dx * cs - dy * sn, v = dx * sn + dy * cs;
    if (v < 0 || v >= rows) return 0;
    const int col = (int)floorf(u + half), r = rows - 1 - (int)floorf(v);
    if (col < 0 || col >= cols || r < 0) return 0;
    const unsigned i = (unsigned)(r * cols + col);
    return (frame[i / 2] >> ((i & 1) * 4)) & 15;
  };
  const int xLo = -half - 6, xHi = half + 6, yLo = -rows - 8, yHi = 4;
  int low = -1000;
  for (int Y = yLo; Y < yHi; Y++)
    for (int X = xLo; X < xHi; X++)
      if (code(X, Y)) { low = Y; break; }
  if (low == -1000) return;
  const int top = y + 7 - low;   // screen row of Y = 0
  auto colourOf = [&](uint8_t k) -> Colour {
    return k == 2 ? c.speckle : k == 3 ? c.moss : k == 4 ? c.shine : c.body;
  };
  for (int Y = yLo; Y < yHi; Y++) {
    for (int X = xLo; X < xHi;) {
      const int start = X;
      const uint8_t k = code(X++, Y);
      while (X < xHi && code(X, Y) == k) ++X;
      if (!k) continue;
      d.setColor(colourOf(k));
      d.fillRect(x + start, top + Y, X - start, 1);
    }
  }
  auto toScreen = [&](float u, float v, float& X, float& Y) { X = u * cs + v * sn; Y = -(v * cs - u * sn); };
  // The elder's three moss blades, standing up from the crown and carried round by the turn.
  if (s == 3) {
    static const float blades[3][2] = {{-0.9f, 2.f}, {-0.25f, 3.f}, {0.45f, 2.f}};
    d.setColor(c.ink);
    for (const auto& b : blades) {
      if (cosf(b[0] + spin) < -0.2f) continue;
      const float t0 = 0.93f, hw = profile(t0) * st.W / 2;
      const float u = radius(b[0], st.depth) * hw * sinf(b[0] + spin);
      for (int k = 0; k < (int)b[1]; k++) {
        float X, Y; toScreen(u, t0 * st.H + 0.6f + k, X, Y);
        d.fillRect(x + (int)floorf(X), top + (int)floorf(Y), 1, 1);
      }
    }
  }
  // Googly eyes, or closed lids when asleep (as in the sleeping-face emoji).
  for (int e = 0; e < 2; e++) {
    const float a = e == 0 ? -st.eyeAlpha : st.eyeAlpha;
    const float f = cosf(a + spin);
    if (f < 0.32f) continue;   // turned away
    const float hw = profile(st.eyeT) * st.W / 2;
    float EX, EY; toScreen(radius(a, st.depth) * hw * sinf(a + spin), st.eyeT * st.H, EX, EY);
    const float ry = st.eyeR, rx = st.eyeR * (0.35f + 0.65f * f);
    auto inEye = [&](int X, int Y) {
      const float qx = (X + 0.5f - EX) / rx, qy = (Y + 0.5f - EY) / ry;
      return qx * qx + qy * qy <= 1.0f;
    };
    if (!asleep) {
      const float* dir = e == 0 ? p.pl : p.pr;
      const float pr = 0.37f * ry, prx = pr * (0.35f + 0.65f * f);
      const float PX = EX + dir[0] * (rx - prx - 1.0f), PY = EY + dir[1] * (ry - pr - 1.0f);
      for (int Y = (int)floorf(EY - ry - 1); Y <= (int)floorf(EY + ry + 1); Y++)
        for (int X = (int)floorf(EX - rx - 1); X <= (int)floorf(EX + rx + 1); X++) {
          if (!inEye(X, Y)) continue;
          const bool rim = !inEye(X + 1, Y) || !inEye(X - 1, Y) || !inEye(X, Y + 1) || !inEye(X, Y - 1);
          const float qx = (X + 0.5f - PX) / prx, qy = (Y + 0.5f - PY) / pr;
          d.setColor((rim || qx * qx + qy * qy <= 1.0f) ? c.ink : c.paper);
          d.fillRect(x + X, top + Y, 1, 1);
        }
    } else {
      d.setColor(c.lid);
      const int thick = s >= 2 ? 1 : 0;   // bolder lids on the bigger rocks
      int lastY = -1000;
      for (int X = (int)floorf(EX - rx + 0.5f); X <= (int)floorf(EX + rx - 0.5f); X++) {
        const float q = (X + 0.5f - EX) / rx;
        const int Y = (int)floorf(EY - 0.15f * ry + 0.55f * ry * (1 - q * q));
        int y0 = Y, y1 = Y;
        if (lastY != -1000) { if (lastY + 1 < y0) y0 = lastY + 1; if (lastY - 1 > y1) y1 = lastY - 1; }
        d.fillRect(x + X, top + y0, 1, y1 - y0 + 1 + thick);
        lastY = Y;
      }
    }
  }
}

}  // namespace LoRaFishRock
