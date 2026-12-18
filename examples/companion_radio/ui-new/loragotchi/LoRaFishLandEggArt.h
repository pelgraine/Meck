#pragma once
// =============================================================================
// LoRaFishLandEggArt.h -- the Land build's egg (meck_max_ble_land, T-Deck Max
// e-ink): a speckled egg resting in the meadow grass, drawn at panel
// resolution straight in Meck's greys (0 ink, 1 75%, 2 50%, 3 25%, 4 paper).
// The shape and shading follow the mock-up E chose on 18 Dec 2026 ("Meadow +
// speckled egg"). LoRaFish.cpp (FishFrame::overlayLandEgg) inks every egg
// pixel that borders the meadow, so the egg always has a solid outline.
//
// Stable look per pet: the speckles are placed from the egg's colour value
// (the same per-pet key Meck-P4's egg uses for its tint). Through the egg
// time a crack grows (progress 20/40/60/80%); in the last 12 seconds
// (hatchPhase 0..4) the egg rocks, a second crack opens and, in the final
// phase, the top of the shell lifts off.
// =============================================================================
#ifdef MECK_LORAFISH
#if LORAGOTCHI_LAND_EDITION

#include <math.h>
#include <stdint.h>

namespace LoRaFishLandEggArt {

static constexpr float EGG_A = 15.0f;    // half width, panel pixels
static constexpr float EGG_B = 19.0f;    // half height
static constexpr float EGG_K = 0.16f;    // narrower top, wider base

inline uint32_t mix(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dUL; x ^= x >> 15; x *= 0x846ca68bUL; return x ^ (x >> 16);
}

// patch: pw x ph greys, -1 = not part of the egg. The egg's base rests on
// row baseY, centred on column cx (patch coordinates).
inline void drawEgg(int8_t* patch, int pw, int ph, int cx, int baseY, uint16_t seed,
                    unsigned progress, bool mystery, int hatchPhase, uint32_t timeMs) {
  for (int i = 0; i < pw * ph; i++) patch[i] = -1;
  const float cy = baseY - EGG_B;
  // Rocking: a small shear about the base. Now and then while waiting, all
  // the time while hatching.
  int tilt = 0;
  if (hatchPhase >= 0) {
    static const int8_t rock[4] = {-2, 0, 2, 0};
    tilt = rock[(timeMs / 180U) & 3U];
  } else {
    const uint32_t beat = (timeMs / 600U) & 7U;
    tilt = beat == 3 ? 1 : beat == 5 ? -1 : 0;
  }
  const bool lidOff = hatchPhase >= 4;
  const float lidV = -0.38f;                 // shell above this lifts off in the last phase
  auto put = [&](int x, int y, int8_t s) {
    if (x >= 0 && y >= 0 && x < pw && y < ph) patch[y * pw + x] = s;
  };
  auto shear = [&](int y) { return tilt * (baseY - y) / 12; };

  // Shell: shading lit from the upper left.
  for (int y = (int)(cy - EGG_B) - 1; y <= baseY + 1; y++) {
    const float v = (y - cy) / EGG_B;
    if (v <= -1.0f || v >= 1.0f) continue;
    const float half = EGG_A * sqrtf(1.0f - v * v) * (1.0f + EGG_K * v);
    for (int x = (int)(cx - half) - 1; x <= (int)(cx + half) + 1; x++) {
      const float u = (x - cx) / half;
      if (u <= -1.0f || u >= 1.0f) continue;
      const float z = 1.0f - u * u - v * v;
      const float light = -0.55f * u - 0.6f * v + 0.6f * sqrtf(z > 0 ? z : 0);
      int8_t s = light > 0.62f ? 4 : light > -0.05f ? 3 : 2;
      int dy = 0;
      if (lidOff && v < lidV) dy = -7;       // the lifted cap
      put(x + shear(y) + (lidOff && v < lidV ? -2 : 0), y + dy, s);
    }
  }
  // Speckles (stable per pet).
  for (unsigned i = 0; i < 9; i++) {
    const uint32_t n = mix(seed * 0x9e3779b9UL + i * 0x85ebca6bUL + 1);
    const float v = -0.75f + (float)(n % 146) / 100.0f;          // -0.75 .. 0.70
    const float u = -0.55f + (float)((n >> 8) % 111) / 100.0f;    // -0.55 .. 0.55
    if (mystery && u > -0.35f && u < 0.35f && v > -0.45f && v < 0.45f) continue;   // room for the "?"
    const int y = (int)(cy + v * EGG_B);
    const float half = EGG_A * sqrtf(1.0f - v * v) * (1.0f + EGG_K * v);
    const int x = (int)(cx + u * half);
    const int wide = (u > -0.3f && u < 0.3f) ? 3 : 2;
    const int dy = (lidOff && v < lidV) ? -7 : 0;
    const int dx = (lidOff && v < lidV) ? -2 : 0;
    for (int j = 0; j < 2; j++)
      for (int k = 0; k < wide; k++) {
        const int px = x + k + shear(y + j) + dx, py = y + j + dy;
        if (px >= 0 && py >= 0 && px < pw && py < ph && patch[py * pw + px] >= 0) patch[py * pw + px] = 0;
      }
  }
  // Mystery egg: a "?" on a paper patch in the middle.
  const int qx = cx - 5, qy = (int)cy - 7;
  auto inLabel = [&](int x, int y) { return mystery && x >= qx - 3 && x < qx + 13 && y >= qy - 2 && y < qy + 16; };
  if (mystery) {
    static const uint8_t q[7] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04};   // 5x7, two pixels per dot
    for (int y = qy - 2; y < qy + 16; y++)
      for (int x = qx - 3; x < qx + 13; x++) {
        const int px = x + shear(y);
        const bool corner = (y == qy - 2 || y == qy + 15) && (x == qx - 3 || x == qx + 12);
        if (!corner && px >= 0 && y >= 0 && px < pw && y < ph && patch[y * pw + px] >= 0) patch[y * pw + px] = 4;
      }
    for (int r = 0; r < 7; r++)
      for (int c = 0; c < 5; c++)
        if (q[r] & (0x10 >> c))
          for (int j = 0; j < 2; j++)
            for (int k = 0; k < 2; k++) {
              const int px = qx + c * 2 + k + shear(qy + r * 2 + j), py = qy + r * 2 + j;
              if (px >= 0 && py >= 0 && px < pw && py < ph && patch[py * pw + px] >= 0) patch[py * pw + px] = 0;
            }
  }
  // Cracks: one zigzag grows through the egg time; a second one opens while hatching.
  static const float crackA[][2] = {{-0.62f, -0.30f}, {-0.30f, -0.42f}, {-0.05f, -0.30f}, {0.22f, -0.44f}, {0.55f, -0.33f}};
  static const float crackB[][2] = {{-0.45f, 0.05f}, {-0.15f, -0.08f}, {0.12f, 0.04f}, {0.42f, -0.06f}};
  auto crackLine = [&](const float (*pts)[2], int segments) {
    for (int sgm = 0; sgm < segments; sgm++) {
      const float u0 = pts[sgm][0], v0 = pts[sgm][1], u1 = pts[sgm + 1][0], v1 = pts[sgm + 1][1];
      for (int t = 0; t <= 12; t++) {
        const float u = u0 + (u1 - u0) * t / 12.0f, v = v0 + (v1 - v0) * t / 12.0f;
        const int y = (int)(cy + v * EGG_B);
        const float half = EGG_A * sqrtf(1.0f - v * v) * (1.0f + EGG_K * v);
        const int x = (int)(cx + u * half) + shear(y);
        if (inLabel(x - shear(y), y)) continue;   // the cracks go round the "?" patch
        if (x >= 0 && y >= 0 && x < pw && y < ph && patch[y * pw + x] >= 0) patch[y * pw + x] = 0;
      }
    }
  };
  if (!lidOff) {
    const int grown = hatchPhase >= 0 ? 4 : progress >= 80 ? 4 : progress >= 60 ? 3 : progress >= 40 ? 2 : progress >= 20 ? 1 : 0;
    crackLine(crackA, grown);
    if (hatchPhase >= 2) crackLine(crackB, 3);
  }
  // Grass blades in front of the egg's foot (ink), as in the mock-up.
  static const int8_t blades[6][3] = {{-13, 7, -1}, {-9, 9, 1}, {-4, 6, 0}, {6, 8, -1}, {11, 10, 1}, {14, 6, 0}};
  for (int b = 0; b < 6; b++)
    for (int s = 0; s < blades[b][1]; s++)
      put(cx + blades[b][0] + (blades[b][2] * s) / 3, baseY - 1 - s, 0);
}

}  // namespace LoRaFishLandEggArt

#endif  // LORAGOTCHI_LAND_EDITION
#endif  // MECK_LORAFISH
