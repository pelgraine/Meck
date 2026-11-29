#pragma once
// =============================================================================
// LoRaFishEggArt.h -- the pet's egg drawn smooth (LoRagotchi-DX v1.2.0 life
// art), for the Meck fish tank (MECK_LORAFISH builds, T-Deck Max e-ink).
//
// Copied unchanged from Meck-P4's lorafish/LoRaFishAquariumArt.cpp (the colour
// and shape helpers and drawEgg only; the drawing surface is cut down to a
// plain RGB565 buffer). Meck-P4's art is a 2D side view of DrToxic's
// LoRagotchi-Aquarium (MIT, https://github.com/DrToxic/LoRagotchi-Aquarium).
// LoRaFish.cpp draws the egg into a small panel-resolution patch and turns it
// into the tank's grey patterns.
// =============================================================================
#ifdef MECK_LORAFISH

#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <esp_heap_caps.h>

namespace LoRaFishEggArt {

// An RGB565 buffer, bw x bh pixels, row by row.
struct LoRaFishEggSurface {
  uint16_t* buf;
  int bw, bh;
};

// The pet's egg (LoRagotchi-DX v1.2.0 life art, drawn smooth): a see-through
// fish egg with its yolk and a curled-up fry, resting with its base at baseY.
struct EggArt {
  float r = 30;              // radius, pixels
  uint16_t tint = 0xFD20;    // the egg's personal colour (RGB565)
  unsigned progress = 0;     // 0..100 through the egg time (the fry grows)
  bool mystery = false;      // Mystery egg: cloudy, with a "?" instead of the fry
  int hatchPhase = -1;       // -1 not hatching; 0..4 the final 12 seconds
  uint32_t timeMs = 0;
  bool shadow = true;        // a soft shadow under it (on the sand)
};

// ---- Colour ------------------------------------------------------------------
struct RGB { float r, g, b; };
static inline RGB unpack(uint16_t c) {
  return { ((c >> 11) & 31) / 31.0f, ((c >> 5) & 63) / 63.0f, (c & 31) / 31.0f };
}
static inline uint16_t pack(float r, float g, float b) {
  int R = (int)(r * 31.0f + 0.5f), G = (int)(g * 63.0f + 0.5f), B = (int)(b * 31.0f + 0.5f);
  R = R < 0 ? 0 : (R > 31 ? 31 : R);
  G = G < 0 ? 0 : (G > 63 ? 63 : G);
  B = B < 0 ? 0 : (B > 31 ? 31 : B);
  return (uint16_t)((R << 11) | (G << 5) | B);
}
static inline uint16_t pack(const RGB& c) { return pack(c.r, c.g, c.b); }
static inline RGB mul(const RGB& c, float k) { return { c.r * k, c.g * k, c.b * k }; }
static inline RGB mix(const RGB& a, const RGB& b, float t) {
  return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}
static inline uint16_t blend565(uint16_t dst, const RGB& src, float a) {
  if (a >= 0.999f) return pack(src);
  const RGB d = unpack(dst);
  return pack(d.r + (src.r - d.r) * a, d.g + (src.g - d.g) * a, d.b + (src.b - d.b) * a);
}

// ---- A drawing target: an RGB565 buffer with a clip rectangle -----------------
struct Target {
  uint16_t* buf; int stride;
  int cx0, cy0, cx1, cy1;   // clip, half-open
  uint8_t* alpha;           // optional coverage plane (front scenery layer)
};
static inline void plot(Target& t, int x, int y, const RGB& c, float a) {
  if (x < t.cx0 || y < t.cy0 || x >= t.cx1 || y >= t.cy1 || a <= 0.004f) return;
  uint16_t& p = t.buf[y * t.stride + x];
  p = blend565(p, c, a);
  if (t.alpha) {
    uint8_t& q = t.alpha[y * t.stride + x];
    const int na = q + (int)(a * (255 - q));
    q = (uint8_t)(na > 255 ? 255 : na);
  }
}

// ---- Shapes -------------------------------------------------------------------
// Shaded ellipse. shade(nx, nup, q) returns the colour at a point: nx, nup are
// the normalised position (-1..1, up positive), q the distance from the centre.
template <class Shade>
static void ellipse(Target& t, float cx, float cy, float rx, float ry, float alpha, Shade shade) {
  if (rx < 0.3f || ry < 0.3f) return;
  const int x0 = (int)floorf(cx - rx - 1), x1 = (int)ceilf(cx + rx + 1);
  const int y0 = (int)floorf(cy - ry - 1), y1 = (int)ceilf(cy + ry + 1);
  const float edge = (rx < ry ? rx : ry);
  for (int y = y0; y <= y1; ++y) {
    if (y < t.cy0 || y >= t.cy1) continue;
    const float dy = (y + 0.5f - cy) / ry;
    for (int x = x0; x <= x1; ++x) {
      if (x < t.cx0 || x >= t.cx1) continue;
      const float dx = (x + 0.5f - cx) / rx;
      const float q2 = dx * dx + dy * dy;
      if (q2 > 1.6f) continue;
      const float q = sqrtf(q2);
      float a = (1.0f - q) * edge + 0.5f;
      if (a <= 0) continue;
      if (a > 1) a = 1;
      plot(t, x, y, shade(dx, -dy, q), a * alpha);
    }
  }
}
static void ellipseFlat(Target& t, float cx, float cy, float rx, float ry, const RGB& c, float alpha = 1.0f) {
  ellipse(t, cx, cy, rx, ry, alpha, [&](float, float, float) { return c; });
}
// The Aquarium's ellipsoid vertex light: .8 + .2 * max(up, 0), a little
// darker towards the rim so the shape reads as round.
static void ellipseLit(Target& t, float cx, float cy, float rx, float ry, const RGB& c, float alpha = 1.0f) {
  ellipse(t, cx, cy, rx, ry, alpha, [&](float, float up, float q) {
    const float rim = 1.0f - 0.18f * q * q * q * q;
    return mul(c, (0.80f + 0.20f * (up > 0 ? up : 0)) * rim);
  });
}

// Filled polygon, anti-aliased by 4 sub-scanlines and fractional span ends.
// Works for concave shapes (even-odd).
// Scratch coverage row: in PSRAM, so it doesn't take the chip's own RAM.
static const int kCoverMax = 1600;
static float* s_cover = nullptr;
static void polygon(Target& t, const float* px, const float* py, int n, const RGB& c, float alpha) {
  if (n < 3) return;
  if (!s_cover) {
    s_cover = (float*)heap_caps_malloc(sizeof(float) * kCoverMax, MALLOC_CAP_SPIRAM);
    if (!s_cover) return;
  }
  float minx = px[0], maxx = px[0], miny = py[0], maxy = py[0];
  for (int i = 1; i < n; ++i) {
    if (px[i] < minx) minx = px[i];
    if (px[i] > maxx) maxx = px[i];
    if (py[i] < miny) miny = py[i];
    if (py[i] > maxy) maxy = py[i];
  }
  int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx);
  int y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
  if (x0 < t.cx0) x0 = t.cx0;
  if (x1 > t.cx1 - 1) x1 = t.cx1 - 1;
  if (y0 < t.cy0) y0 = t.cy0;
  if (y1 > t.cy1 - 1) y1 = t.cy1 - 1;
  const int w = x1 - x0 + 1;
  if (w <= 0 || y1 < y0 || w > kCoverMax) return;
  float xs[16];
  for (int y = y0; y <= y1; ++y) {
    memset(s_cover, 0, sizeof(float) * w);
    bool any = false;
    for (int sub = 0; sub < 4; ++sub) {
      const float sy = y + (sub + 0.5f) * 0.25f;
      int k = 0;
      for (int i = 0, j = n - 1; i < n && k < 16; j = i++) {
        const float ya = py[i], yb = py[j];
        if ((ya <= sy && yb > sy) || (yb <= sy && ya > sy)) {
          xs[k++] = px[i] + (sy - ya) * (px[j] - px[i]) / (yb - ya);
        }
      }
      for (int a = 1; a < k; ++a) {   // sort the crossings
        const float v = xs[a]; int b = a - 1;
        while (b >= 0 && xs[b] > v) { xs[b + 1] = xs[b]; --b; }
        xs[b + 1] = v;
      }
      for (int a = 0; a + 1 < k; a += 2) {
        float l = xs[a] - x0, r = xs[a + 1] - x0;
        if (r <= 0 || l >= w) continue;
        if (l < 0) l = 0;
        if (r > w) r = w;
        const int li = (int)l, ri = (int)r;
        any = true;
        if (li == ri) { s_cover[li] += (r - l) * 0.25f; continue; }
        s_cover[li] += (1.0f - (l - li)) * 0.25f;
        for (int q = li + 1; q < ri && q < w; ++q) s_cover[q] += 0.25f;
        if (ri < w) s_cover[ri] += (r - ri) * 0.25f;
      }
    }
    if (!any) continue;
    for (int q = 0; q < w; ++q) {
      const float a = s_cover[q] > 1 ? 1 : s_cover[q];
      if (a > 0.004f) plot(t, x0 + q, y, c, a * alpha);
    }
  }
}
// A thick line (each segment a quad, rounded joints).
static void thickLine(Target& t, const float* px, const float* py, int n, float width, const RGB& c, float alpha = 1.0f) {
  const float h = width * 0.5f;
  for (int i = 0; i + 1 < n; ++i) {
    float dx = px[i + 1] - px[i], dy = py[i + 1] - py[i];
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) continue;
    const float nx = -dy / len * h, ny = dx / len * h;
    const float qx[4] = { px[i] + nx, px[i + 1] + nx, px[i + 1] - nx, px[i] - nx };
    const float qy[4] = { py[i] + ny, py[i + 1] + ny, py[i + 1] - ny, py[i] - ny };
    polygon(t, qx, qy, 4, c, alpha);
    if (i > 0 && h > 1.2f) ellipseFlat(t, px[i], py[i], h, h, c, alpha);
  }
}

// A curled fry inside the egg: a tapering body bent round the yolk, head first.
static void eggFry(Target& t, float cx, float cy, float r, float grow, float wiggle, const RGB& body) {
  const float rr = r * .58f, span = (2.6f + 1.4f * grow) + wiggle;   // radians of curl
  const float a0 = 3.55f + wiggle * .5f;
  const int N = 48;
  for (int i = N; i >= 0; --i) {
    const float f = i / (float)N, ang = a0 + span * f;
    const float rad = r * (.15f * (1 - f) + .035f) * (.75f + .25f * grow);
    ellipseFlat(t, cx + rr * cosf(ang), cy + rr * sinf(ang), rad, rad, body, .92f);
  }
  for (int i = N / 2; i <= N; ++i) {   // a fine fin fringe along the tail
    const float f = i / (float)N, ang = a0 + span * f;
    ellipseFlat(t, cx + (rr + r * .06f) * cosf(ang), cy + (rr + r * .06f) * sinf(ang), r * .04f, r * .04f,
                mix(body, { 1, 1, 1 }, .35f), .5f);
  }
  const float hx = cx + rr * cosf(a0), hy = cy + rr * sinf(a0), er = r * (.07f + .05f * grow);
  ellipseFlat(t, hx, hy, er, er, { .07f, .08f, .11f });
  ellipseFlat(t, hx - er * .3f, hy - er * .35f, er * .32f, er * .32f, { .92f, .95f, 1 });
}

// A tiny hatched fish, swimming up out of the opened egg.
static void eggHatchling(Target& t, float cx, float cy, float r, const RGB& body, float timeS) {
  const float L = r * .55f, wag = sinf(timeS * 14) * .12f;
  const float tx[3] = { cx - L * .45f, cx - L * .95f, cx - L * .95f };
  const float ty[3] = { cy, cy - L * (.32f + wag), cy + L * (.32f - wag) };
  polygon(t, tx, ty, 3, mix(body, { 1, 1, 1 }, .2f), .9f);
  ellipseLit(t, cx, cy, L * .5f, L * .24f, body);
  ellipseFlat(t, cx + L * .28f, cy - L * .05f, L * .07f, L * .07f, { .07f, .08f, .11f });
}

static void drawEgg(LoRaFishEggSurface* s, int cxi, int baseY, const EggArt& e) {
  if (!s || !s->buf || e.r < 3) return;
  Target t{ s->buf, s->bw, 0, 0, s->bw, s->bh, nullptr };
  const float r = e.r, timeS = (e.timeMs % 3600000u) / 1000.0f;
  const float grow = e.progress > 100 ? 1.0f : e.progress / 100.0f;
  const RGB tint = unpack(e.tint);
  const RGB amber = mix({ 1.0f, .74f, .40f }, tint, .35f);
  const RGB rim = mix({ 1.0f, .52f, .22f }, tint, .35f);
  // Bob gently on the sand; restless near hatching; a hard wobble as it opens.
  float wob = sinf(timeS * 1.7f) * .03f * r;
  if (e.progress >= 80) wob += sinf(timeS * 9.0f) * .035f * r;
  if (e.hatchPhase == 0) wob = sinf(timeS * 16.0f) * .08f * r;
  const float cx = cxi + wob, cy = baseY - r * .94f;
  if (e.shadow) ellipseFlat(t, cxi, baseY + r * .02f, r * .95f, r * .2f, { .04f, .07f, .06f }, .35f);

  const bool opened = e.hatchPhase >= 1;
  // The jelly: see-through in the middle, denser at the rim; a Mystery egg is cloudy.
  {
    const float split = opened ? (e.hatchPhase * .14f * r) : 0;   // halves part as it opens
    const int x0 = (int)floorf(cx - r - split - 2), x1 = (int)ceilf(cx + r + split + 2);
    const int y0 = (int)floorf(cy - r - 2), y1 = (int)ceilf(cy + r + 2);
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        float dx = x + .5f - cx, dy = y + .5f - cy;
        if (opened) {   // the two halves slide apart; later only the lower cradle stays
          if (fabsf(dx) < split) continue;
          dx += dx < 0 ? split : -split;
          if (e.hatchPhase >= 3 && dy < -r * .15f) continue;
        }
        const float d = sqrtf(dx * dx + dy * dy);
        if (d > r + 1) continue;
        const float cov = d < r ? 1 : (r + 1 - d);
        const float q = d / r, nz = sqrtf(q < 1 ? 1 - q * q : 0), edge = 1 - nz;
        RGB c = mix(amber, rim, edge);
        float a = .30f + .55f * powf(edge, 1.6f);
        if (e.mystery) { c = mix({ .96f, .93f, .88f }, c, .45f); a = .62f + .3f * edge; }
        if (opened) a *= (e.hatchPhase >= 4 ? .45f : .85f);
        plot(t, x, y, c, a * cov);
      }
    }
  }
  if (!opened) {
    if (!e.mystery) {
      // Yolk with its oil droplet, then the fry once it has started to form.
      ellipseLit(t, cx, cy + r * .08f, r * .40f, r * .38f, mix({ 1, .66f, .14f }, tint, .15f), .85f);
      ellipseFlat(t, cx + r * .12f, cy - r * .02f, r * .09f, r * .09f, { 1, .93f, .62f }, .95f);
      if (e.progress >= 8) {
        const float wiggle = sinf(timeS * (e.progress >= 80 ? 6.0f : 1.4f)) * (e.progress >= 80 ? .22f : .08f);
        eggFry(t, cx, cy, r, grow, wiggle, mix({ .78f, .66f, .55f }, tint, .25f));
      }
    } else {
      // Mystery egg: a soft "?" in place of the fry.
      const float qx[6] = { cx - r * .22f, cx - r * .14f, cx + r * .10f, cx + r * .20f, cx + r * .02f, cx };
      const float qy[6] = { cy - r * .28f, cy - r * .44f, cy - r * .44f, cy - r * .22f, cy - r * .02f, cy + r * .14f };
      thickLine(t, qx, qy, 6, r * .11f, mix(rim, { .3f, .2f, .1f }, .5f), .9f);
      ellipseFlat(t, cx, cy + r * .36f, r * .07f, r * .07f, mix(rim, { .3f, .2f, .1f }, .5f), .9f);
    }
    // The membrane: a thin bright ring, and the light's highlight.
    for (int k = 0; k < 2; ++k) {
      const float rr = r - .8f - k * .9f;
      const int n = (int)(rr * 6.3f);
      for (int i = 0; i < n; ++i) {
        const float ang = i * 6.2832f / n;
        plot(t, (int)(cx + rr * cosf(ang)), (int)(cy + rr * sinf(ang)), { 1, .9f, .72f }, k ? .25f : .45f);
      }
    }
    ellipseFlat(t, cx - r * .38f, cy - r * .42f, r * .20f, r * .13f, { 1, 1, .97f }, .75f);
    ellipseFlat(t, cx + r * .30f, cy + r * .40f, r * .07f, r * .05f, { 1, 1, .97f }, .35f);
  } else {
    // Opening: the fry straightens and swims up out of the egg.
    const float rise = (e.hatchPhase - 1) * .42f * r;
    eggHatchling(t, cx, cy - rise, r, mix({ .80f, .68f, .56f }, tint, .3f), timeS);
  }
}

}  // namespace LoRaFishEggArt

#endif  // MECK_LORAFISH
