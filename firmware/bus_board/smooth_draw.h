// Smooth drawing for the new theme and the plain look: gradients, rounded boxes, shapes and text with
// soft edges. Everything is worked out while drawing into the strip (`band`), so it
// needs no buffers of its own. Coordinates are screen pixels.
#pragma once
#include "smooth_fonts.h"

enum Align { LEFT_AT, MIDDLE_AT, RIGHT_AT };

static inline uint16_t swap16(uint16_t v) { return v >> 8 | v << 8; }  // the strip holds bytes in screen order
static inline uint16_t *bandRow(int y) { return (uint16_t *)band.getPointer() + (y - bandY) * W; }

// Mixes a 16-bit colour into a pixel, a = 0..256. `round` (0..255) can vary per pixel to hide bands.
static inline void mixPixel(uint16_t *p, uint16_t c, int a, int round = 128) {
  uint16_t o = swap16(*p);
  int r = o >> 11, g = (o >> 5) & 63, b = o & 31;
  r += ((c >> 11) - r) * a + round >> 8;
  g += (((c >> 5) & 63) - g) * a + round >> 8;
  b += ((c & 31) - b) * a + round >> 8;
  *p = swap16(r << 11 | g << 5 | b);
}

// The screen has only 32 to 64 steps per colour; a fine 4x4 pattern hides the bands in gradients.
static const uint8_t DITHER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static uint16_t dithered(uint32_t hex, int x, int y, int light = 0) {
  int t = DITHER[y & 3][x & 3];
  auto ch = [&](int v, int steps) { return (constrain(v + light, 0, 255) * steps * 16 / 255 + t) >> 4; };
  return ch(hex >> 16, 31) << 11 | ch((hex >> 8) & 255, 63) << 5 | ch(hex & 255, 31);
}

static uint32_t glossAt(const Gloss &g, float t) {
  return t < 0.5f ? lerpHex(g.a, g.b, t * 2) : lerpHex(g.c, g.d, t * 2 - 1);
}

// A box with rounded corners (r = 0 for square ones). Only columns x0..x1-1 are drawn.
// Only the corners need the slow per-pixel sums; the straight part between them is filled.
static void glossBox(int x, int y, int w, int h, float r, const Gloss &g, int alpha = 256, int x0 = 0, int x1 = W) {
  const int from = max(x, x0), to = min(x + w, x1);
  for (int sy = max(y, bandY); sy < min(y + h, bandY + bandHeight); sy++) {
    uint32_t hex = glossAt(g, h > 1 ? (sy - y) / float(h - 1) : 0);
    uint16_t c[4], swapped[4];
    for (int i = 0; i < 4; i++) c[i] = dithered(hex, i, sy), swapped[i] = swap16(c[i]);
    float in = sy - y + 0.5f, cy = in < r ? r - in : in > h - r ? in - (h - r) : 0;
    uint16_t *row = bandRow(sy);
    int corner = cy > 0 ? (int)ceilf(r) : 0;  // columns at each end that a corner can reach
    int left = min(max(from, x + corner), to), right = max(min(to, x + w - corner), left);
    auto curved = [&](int a0, int a1) {
      for (int sx = a0; sx < a1; sx++) {
        int a = alpha;
        float ix = sx - x + 0.5f, cx = ix < r ? r - ix : ix > w - r ? ix - (w - r) : 0;
        if (cx > 0) a = alpha * constrain(r + 0.5f - sqrtf(cx * cx + cy * cy), 0.f, 1.f);
        if (a >= 256) row[sx] = swapped[sx & 3];
        else if (a > 0) mixPixel(row + sx, c[sx & 3], a);
      }
    };
    curved(from, left);
    if (alpha >= 256) for (int sx = left; sx < right; sx++) row[sx] = swapped[sx & 3];
    else if (alpha > 0) for (int sx = left; sx < right; sx++) mixPixel(row + sx, c[sx & 3], alpha);
    curved(right, to);
  }
}
static void box(int x, int y, int w, int h, float r, uint32_t hex, int alpha = 256) {
  glossBox(x, y, w, h, r, Gloss{hex, hex, hex, hex}, alpha);
}

// Fills the strip with a gradient, plus a faint woven texture if `linen`.
static void smoothBackground(const Grad &g, bool linen) {
  uint8_t weave[W];  // which of the three shades each column gets
  for (int x = 0; x < W; x++) weave[x] = linen ? hash32(x + 7) % 3 : 1;
  for (int y = 0; y < bandHeight; y++) {
    int sy = bandY + y;
    uint32_t hex = gradAt(g, sy);
    int rowLight = linen ? (int)(hash32(sy + 900) % 3) * 2 - 2 : 0;
    uint16_t c[3][4], *row = bandRow(sy);
    for (int k = 0; k < 3; k++)
      for (int i = 0; i < 4; i++) c[k][i] = swap16(dithered(hex, i, sy, linen ? rowLight + k * 2 - 2 : 0));
    for (int x = 0; x < W; x++) row[x] = c[weave[x]][x & 3];
  }
}

// Any shape with soft edges: `d(x, y)` is the distance to its edge, negative inside.
template <class F>
static void shape(float x0, float y0, float x1, float y1, F d, uint32_t hex, int alpha = 256) {
  uint16_t c = c565(hex);
  for (int y = max((int)floorf(y0) - 1, bandY); y < min((int)ceilf(y1) + 1, bandY + bandHeight); y++)
    for (int x = max((int)floorf(x0) - 1, 0); x < min((int)ceilf(x1) + 1, W); x++) {
      int a = alpha * constrain(0.5f - d(x + 0.5f, y + 0.5f), 0.f, 1.f);
      if (a > 0) mixPixel(bandRow(y) + x, c, a);
    }
}
// Distance to a line with round ends.
static float strokeDist(float px, float py, float ax, float ay, float bx, float by, float r) {
  float dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
  float t = len > 0 ? constrain(((px - ax) * dx + (py - ay) * dy) / len, 0.f, 1.f) : 0;
  return hypotf(px - ax - t * dx, py - ay - t * dy) - r;
}
static void stroke(float ax, float ay, float bx, float by, float r, uint32_t hex, int alpha = 256) {
  shape(min(ax, bx) - r, min(ay, by) - r, max(ax, bx) + r, max(ay, by) + r,
        [=](float x, float y) { return strokeDist(x, y, ax, ay, bx, by, r); }, hex, alpha);
}
static void dot(float x, float y, float r, uint32_t hex, int alpha = 256) { stroke(x, y, x, y, r, hex, alpha); }

// ---- text ----
static int textFrom = 0, textTo = W;  // only these columns get text
static const SmoothGlyph *glyphFor(const SmoothFont &f, char ch) {
  if (!f.chars) return ch >= 32 && ch < 127 ? &f.glyphs[ch - 32] : nullptr;
  const char *p = ch ? strchr(f.chars, ch) : nullptr;
  return p ? &f.glyphs[p - f.chars] : nullptr;
}
static int smoothWidth(const String &s, const SmoothFont &f) {
  int w = 0;
  for (const char *p = s.c_str(); *p; p++)
    if (const SmoothGlyph *g = glyphFor(f, *p)) w += g->advance;
  return (w + 8) >> 4;
}
static void smoothGlyphs(const String &s, int x, int base, uint32_t hex, const SmoothFont &f, int alpha) {
  uint16_t c = c565(hex);
  int pen = x * 16;
  for (const char *p = s.c_str(); *p; p++) {
    const SmoothGlyph *g = glyphFor(f, *p);
    if (!g) continue;
    int gx = ((pen + 8) >> 4) + g->left, gy = base + g->top;
    pen += g->advance;
    for (int r = max(0, bandY - gy); r < g->h && gy + r < bandY + bandHeight; r++) {
      uint16_t *row = bandRow(gy + r);
      for (int i = 0; i < g->w; i++) {
        int at = r * g->w + i, v = f.bits[g->at + (at >> 1)];
        v = at & 1 ? v & 15 : v >> 4;
        if (v && gx + i >= textFrom && gx + i < textTo) mixPixel(row + gx + i, c, v * alpha / 15);
      }
    }
  }
}
// Text with its baseline at y. The shadow is one pixel above, which makes letters look
// pressed in (or one below, with a light shadow under dark letters).
static void smoothText(const String &s, int x, int y, uint32_t hex, const SmoothFont &f, Align al = LEFT_AT,
                       int shadowAlpha = 200, uint32_t shadow = 0x000000, int shadowDy = -1) {
  if (al != LEFT_AT) x -= al == RIGHT_AT ? smoothWidth(s, f) : smoothWidth(s, f) / 2;
  if (shadowAlpha) smoothGlyphs(s, x, y + shadowDy, shadow, f, shadowAlpha);
  smoothGlyphs(s, x, y, hex, f, 256);
}
// The first of these fonts in which `s` fits; if none does, shortens `s` for the last one.
static const SmoothFont &fitText(String &s, int maxW, std::initializer_list<const SmoothFont *> fonts) {
  const SmoothFont *last = nullptr;
  for (const SmoothFont *f : fonts) {
    last = f;
    if (smoothWidth(s, *f) <= maxW) return *f;
  }
  while (s.length() && smoothWidth(s + "...", *last) > maxW) s.remove(s.length() - 1);
  s.trim();
  s += "...";
  return *last;
}
