// The new theme (NEW_THEME in config.h): black gloss bars, dark panels, slightly
// pressed-in letters, and a big clock over the animated weather.
//
// Same data and rules as the original screens in bus_board.ino and music.ino. It uses
// no extra memory: letters are in flash and the rest is worked out per strip.
#include "smooth_draw.h"

static const Grad LINEN = {0x3A3D42, 0x1B1D20, 0.7f, 0x121315};
static const Gloss BAR_BLACK = {0x4B4E53, 0x26282B, 0x17181A, 0x0C0D0E};
static const uint32_t WHITE = 0xFFFFFF, GREY = 0xAEB4BC, SKY_BLUE = 0x8CC0FA, AMBER = 0xF5B94A, GREEN = 0x7BDD6B;

static void beginNew(int y0, const Grad &g, bool linen) {
  bandY = y0;
  bandHeight = BAND_H;
  smoothBackground(g, linen);
}

// Black glossy bar across the top (or bottom) of the screen.
static void blackBar(int y, int h) {
  glossBox(0, y, W, h, 0, BAR_BLACK);
  box(0, y, W, 1, 0, 0x73777D);
  box(0, y + h - 1, W, 1, 0, 0x000000);
}

void showMessageNew(const String &title, const String &detail) {
  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginNew(y0, LINEN, true);
    smoothText(title, W / 2, 114, WHITE, B20, MIDDLE_AT);
    smoothText(detail, W / 2, 140, GREY, R15, MIDDLE_AT);
    endBand();
  }
}

// ---- bus times ----
static bool isLight(uint32_t c) {
  return ((c >> 16) & 255) * 299 + ((c >> 8) & 255) * 587 + (c & 255) * 114 > 165000;
}

void drawBusNew(const BusData &b, time_t now, uint32_t ms) {
  String st = getStatus();
  bool offline = b.ok && busFailing && ms - busOkAt > OFFLINE_AFTER_MS;
  auto minsTo = [&](const Departure &d) { return (d.expected - now) / 60.0; };
  Departure up[6];
  int n = 0;
  for (int i = 0; i < b.n; i++)
    if (minsTo(b.deps[i]) > -0.5) up[n++] = b.deps[i];
  int next = -1, target = -1;  // the next bus, and the first one I can still catch
  for (int i = 0; i < n; i++) {
    if (up[i].cancelled) continue;
    if (next < 0) next = i;
    if (target < 0 && minsTo(up[i]) - WALK_MIN >= -0.25) target = i;
  }

  // Everything that's the same for each strip is worked out once.
  String clockS = clockSet() ? fmtTime(now) : "";
  int badgeW = b.route != "" ? smoothWidth(b.route, B13) + 14 : 0;
  bool lightBadge = isLight(b.routeColor);
  const Gloss badge = {lerpHex(b.routeColor, 0xFFFFFF, 0.4f), lerpHex(b.routeColor, 0xFFFFFF, 0.14f), b.routeColor,
                       lerpHex(b.routeColor, 0x000000, 0.1f)};
  int titleFrom = 8 + badgeW + 8, titleTo = W - 9 - smoothWidth(clockS, B13) - 8;
  String title = b.dest != "" ? b.dest : "Bus times";
  const SmoothFont &titleF = fitText(title, titleTo - titleFrom, {&B17, &B15, &B13});
  int half = smoothWidth(title, titleF) / 2 + 1;  // centred on the screen when there's room
  int titleX = constrain(W / 2, titleFrom + half, max(titleFrom + half, titleTo - half));
  String stopName = b.stop, stopId = "";
  int hash = b.stop.indexOf("   #");
  if (hash >= 0) stopName = b.stop.substring(0, hash), stopId = b.stop.substring(hash + 3);
  fitText(stopName, W - 36 - smoothWidth(stopId, R12), {&B12});

  String big = "--", unit = "", right, tag, late;
  const SmoothFont *bigF = &B62;
  if (!b.ok || next < 0) {
    right = !b.ok ? (st == "" ? "Loading" : st) : offline ? (st == "" ? "Offline" : st) : "No buses soon";
  } else {
    const Departure &d = up[next];
    float mins = minsTo(d);
    String at = fmtTime(d.expected);
    if (mins > SOON_WINDOW_MIN) {  // far off: show the clock time
      big = at.substring(0, at.length() - 3);
      unit = at.substring(at.length() - 2);
      bigF = &B44;
      right = sameDay(d.expected, now) ? "First bus today" : "First bus tmrw";
    } else {
      big = mins < 1 ? "Due" : String((int)floor(mins));
      unit = mins < 1 ? "" : "min";
      right = at;
    }
    if (d.realtime && !offline) {
      int diff = lround((d.expected - d.scheduled) / 60.0);
      if (diff >= 2) late = String(diff) + " late";
      if (diff <= -2) late = String(-diff) + " early";
    }
    tag = offline ? "Offline" : d.realtime ? "Live" : "Scheduled";
  }
  int bigW = smoothWidth(big, *bigF);
  int bigEnd = 18 + bigW + 5 + smoothWidth(unit, B17);
  const SmoothFont &rightF = fitText(right, W - 20 - bigEnd - 10, {&B17, &B15, &B13, &B12});

  // The "when do I leave?" bar: colours of the filled and the empty part
  static const Gloss GO_ON = {0x9AD78A, 0x55AE3F, 0x3C9A27, 0x2F8219}, GO_OFF = {0x46573F, 0x33422E, 0x2A3826, 0x243120};
  static const Gloss READY_ON = {0xFFE49A, 0xF9C541, 0xF1B117, 0xDC9A08}, READY_OFF = {0x655734, 0x4D4124, 0x42371C, 0x382E16};
  static const Gloss NOW_ON = {0xF09593, 0xD84341, 0xC5211F, 0xAB1513}, NOW_LOW = {0xB06462, 0x98302F, 0x861917, 0x6F100F};
  static const Gloss IDLE_OFF = {0x5A5E65, 0x43464C, 0x383B40, 0x2E3035};
  const Gloss *on = &IDLE_OFF, *off = &IDLE_OFF;
  float frac = 0;
  String msg = "No rush";
  if (!b.ok || !clockSet()) {
    msg = st == "" ? "Loading" : st;
  } else if (target >= 0 && minsTo(up[target]) <= SOON_WINDOW_MIN) {
    int leaveIn = floor(minsTo(up[target]) - WALK_MIN);
    frac = constrain((20 - leaveIn) / 20.0, 0.04, 1.0);
    String missed = target != next ? "Missed " + fmtTime(up[next].expected) + ", " : "";
    if (leaveIn <= 1) {
      on = off = (ms / 500) % 2 ? &NOW_LOW : &NOW_ON;
      msg = missed + (missed == "" ? "Leave now" : "leave now");
    } else if (leaveIn <= 5) {
      on = &READY_ON, off = &READY_OFF;
      msg = missed + (missed == "" ? "Get ready, leave in " : "leave in ") + String(leaveIn) + " min";
    } else {
      on = &GO_ON, off = &GO_OFF;
      msg = missed + (missed == "" ? "Leave in " : "leave in ") + String(leaveIn) + " min";
    }
  }
  const SmoothFont &msgF = fitText(msg, W - 32, {&B16, &B15, &B13});
  int fillTo = 8 + (int)((W - 16) * frac);

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginNew(y0, LINEN, true);
    // Title bar: route, where it's going, the time
    blackBar(0, 32);
    if (badgeW) {
      box(8, 5, badgeW, 22, 5, 0x000000);
      glossBox(9, 6, badgeW - 2, 20, 4, badge);
      if (lightBadge) smoothText(b.route, 8 + badgeW / 2, 21, 0x000000, B13, MIDDLE_AT, 100, WHITE, 1);
      else smoothText(b.route, 8 + badgeW / 2, 21, WHITE, B13, MIDDLE_AT, 115);
    }
    smoothText(title, titleX, 22, WHITE, titleF, MIDDLE_AT);
    smoothText(clockS, W - 9, 21, WHITE, B13, RIGHT_AT);
    smoothText(stopName, 14, 47, GREY, B12);
    smoothText(stopId, W - 14, 47, 0x9BA2AB, R12, RIGHT_AT);

    // One dark panel with the next bus and the three after it
    box(8, 54, W - 16, 140, 9, WHITE, 33);  // light along its bottom edge
    box(8, 53, W - 16, 140, 9, 0x000000);
    glossBox(9, 54, W - 18, 138, 8, Gloss{0x3E4146, 0x2A2C30, 0x2A2C30, 0x212326});
    box(17, 54, W - 34, 1, 0, WHITE, 56);
    smoothText(big, 18, 111, WHITE, *bigF);
    smoothText(unit, 18 + bigW + 5, 111, GREY, B17);
    smoothText(right, W - 20, 81, WHITE, rightF, RIGHT_AT);
    if (tag == "Scheduled") {
      smoothText(tag, W - 20, 102, GREY, R13, RIGHT_AT);
    } else if (tag != "") {
      uint32_t col = offline ? AMBER : GREEN;
      int x = W - 20 - smoothWidth(tag, B13) - 9;
      smoothText(tag, W - 20, 102, col, B13, RIGHT_AT);
      dot(x, 97.5f, 6, col, 64);  // a small lit lamp
      dot(x, 97.5f, 4, lerpHex(col, 0x000000, 0.65f));
      dot(x, 97.5f, 3, col);
      dot(x, 96.5f, 1.4f, lerpHex(col, WHITE, 0.75f));
      if (late != "") smoothText(late, x - 10, 102, AMBER, R13, RIGHT_AT);
    }
    int row = 0;
    for (int i = 0; i < n && row < 3; i++) {
      if (i == next) continue;
      const Departure &d = up[i];
      int y = 120 + row++ * 24;
      box(9, y, W - 18, 1, 0, 0x000000, 192);
      box(9, y + 1, W - 18, 1, 0, WHITE, 26);
      String t = fmtTime(d.expected) + (sameDay(d.expected, now) ? "" : " tmrw");
      smoothText(t, 18, y + 17, d.cancelled ? 0x8E959E : 0xF2F4F6, B15);
      if (d.cancelled) {
        box(17, y + 12, smoothWidth(t, B15) + 2, 1, 0, 0x8E959E);
        smoothText("Cancelled", W - 20, y + 17, 0xF08A86, R15, RIGHT_AT);
      } else if (minsTo(d) <= SOON_WINDOW_MIN) {
        smoothText(String((int)floor(minsTo(d))) + " min", W - 20, y + 17, SKY_BLUE, R15, RIGHT_AT);
      }
    }

    // Leave bar
    box(8, 201, W - 16, 33, 8, WHITE, 33);
    box(8, 200, W - 16, 33, 8, 0x000000);
    glossBox(9, 201, W - 18, 31, 7, *off);
    if (frac > 0) glossBox(9, 201, W - 18, 31, 7, *on, 256, 0, fillTo);
    if (on == &READY_ON) {  // dark letters on the amber, light ones past its end
      textTo = fillTo;
      smoothText(msg, W / 2, 222, 0x3B2900, msgF, MIDDLE_AT, 90, WHITE, 1);
      textFrom = fillTo, textTo = W;
      smoothText(msg, W / 2, 222, 0xFFF3D0, msgF, MIDDLE_AT);
      textFrom = 0;
    } else {
      smoothText(msg, W / 2, 222, WHITE, msgF, MIDDLE_AT, 128);
    }
    endBand();
  }
}

// ---- now playing ----
static const int NEW_ART_Y = 35, NEW_REFL = 20;

static void drawArtNew(bool dim) {
  if (bandY < NEW_ART_Y + ART + 1 && bandY + bandHeight >= NEW_ART_Y) box(ART_X - 1, NEW_ART_Y - 1, ART + 2, ART + 2, 0, 0x000000);
  for (int y = max(NEW_ART_Y, bandY); y < min(NEW_ART_Y + ART + 2 + NEW_REFL, bandY + bandHeight); y++) {
    int r = y - NEW_ART_Y, a = dim ? 141 : 256;  // paused: 55%
    if (r >= ART) {  // reflection, fading out
      int down = r - ART - 2;
      if (down < 0) continue;
      a = a * 0.37f * (1 - (down + 0.5f) / NEW_REFL);
      r = ART - 1 - down;
    }
    uint16_t *row = bandRow(y) + ART_X;
    for (int i = 0; i < ART; i++) mixPixel(row + i, artBuf[r * ART + i], a);
  }
  box(ART_X, NEW_ART_Y, ART, 1, 0, WHITE, dim ? 45 : 90);
}
static void drawNoArtNew() {
  box(ART_X - 1, NEW_ART_Y - 1, ART + 2, ART + 2, 0, 0x000000);
  glossBox(ART_X, NEW_ART_Y, ART, ART, 0, Gloss{0x4A4D53, 0x34373C, 0x34373C, 0x26282B});
  box(ART_X, NEW_ART_Y, ART, 1, 0, WHITE, 50);
  const float x = ART_X + 58, y = NEW_ART_Y + 96;  // two joined notes
  const uint32_t c = 0x6B7078;
  dot(x - 7, y, 9, c);
  dot(x + 33, y - 8, 9, c);
  stroke(x, y, x, y - 50, 2, c);
  stroke(x + 40, y - 8, x + 40, y - 58, 2, c);
  stroke(x + 1, y - 48, x + 39, y - 56, 4, c);
}

static void infoLine(const String &s, int y, uint32_t col, const SmoothFont &f, bool bold) {
  if (isWideText(s)) drawWide(s, INFO_X + 2, y, col, bold);
  else smoothText(s, INFO_X + 2, y, col, f);
}

void drawMusicNew(const Track &t, time_t now) {
  const bool idle = !t.active, paused = t.active && !t.playing;
  const int infoW = W - INFO_X - 2 - 8;

  String title[3], artist[1], album[2], next[1];
  int nTitle, nArtist = 0, nAlbum = 0, nNext = 0;
  wrapMeasure = [](const String &s) { return smoothWidth(s, B20); };
  wrapBold = true;
  nTitle = wrapText(t.error != "" ? String("Spotify needs reconnecting") : !idle ? cleanText(t.title) :
                    String(t.ok ? "Nothing playing" : "Checking Spotify"), infoW, 3, title);
  wrapBold = false;
  wrapMeasure = [](const String &s) { return smoothWidth(s, R15); };
  if (!idle && t.error == "") nArtist = wrapText(cleanText(t.artist), infoW, 1, artist);
  wrapMeasure = [](const String &s) { return smoothWidth(s, R13); };
  if (t.error != "") nAlbum = wrapText("Run spotify_login.py on the PC", infoW, 2, album);
  else if (!idle) {
    if (nTitle < 3) nAlbum = wrapText(cleanText(t.album), infoW, 2, album);  // no room under a long title
    int who = t.next.indexOf("  -  ");  // there's only room for the title
    nNext = wrapText(cleanText(who > 0 ? t.next.substring(0, who) : t.next), infoW, 1, next);
  }
  wrapMeasure = nullptr;
  uint32_t pos = trackPosition(t);
  String clockS = clockSet() ? fmtTime(now) : "";

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginNew(y0, LINEN, true);
    blackBar(0, 28);
    smoothText(paused ? "Paused" : "Now Playing", W / 2, 20, WHITE, B16, MIDDLE_AT);
    smoothText(clockS, W - 9, 20, WHITE, B13, RIGHT_AT);

    if (t.hasArt && !idle && !artDecoding) drawArtNew(paused);
    else drawNoArtNew();

    int y = 58;
    for (int i = 0; i < nTitle; i++, y += 23) infoLine(title[i], y, WHITE, B20, true);
    for (int i = 0; i < nArtist; i++, y += 20) infoLine(artist[i], y, 0xC3C8CF, R15, false);
    for (int i = 0; i < nAlbum; i++, y += 16) infoLine(album[i], y, 0x9BA2AB, R13, false);
    if (nNext) {
      smoothText("Up next", INFO_X + 2, 156, 0x9BA2AB, B12);
      infoLine(next[0], 172, 0xC3C8CF, R13, false);
    }

    // Bottom bar with the slider
    blackBar(200, 40);
    if (!idle) {
      const int bx = 48, bw = W - 96, cy = 220;
      smoothText(fmtDur(pos), 10, 225, 0xE4E7EB, B13);
      smoothText(fmtDur(t.duration), W - 10, 225, 0xE4E7EB, B13, RIGHT_AT);
      glossBox(bx, cy - 4, bw, 9, 4, Gloss{0x0A0A0B, 0x222325, 0x222325, 0x3A3D42});
      glossBox(bx + 1, cy - 3, bw - 2, 7, 3, Gloss{0xB9BCC1, 0xF2F3F5, 0xF2F3F5, 0xFFFFFF});
      if (t.duration) {
        int kx = bx + 8 + (int)((uint64_t)(bw - 16) * pos / t.duration);
        if (paused) glossBox(bx + 1, cy - 3, bw - 2, 7, 3, Gloss{0x5D6269, 0x8A8F97, 0x8A8F97, 0xAEB4BC}, 256, 0, kx);
        else glossBox(bx + 1, cy - 3, bw - 2, 7, 3, Gloss{0x2B5FA8, 0x4E8FE0, 0x4E8FE0, SKY_BLUE}, 256, 0, kx);
        dot(kx, cy + 1.5f, 9, 0x000000, 128);
        dot(kx, cy + 0.5f, 8.5f, 0x6D7278);
        glossBox(kx - 8, cy - 8, 16, 16, 8, Gloss{0xFFFFFF, 0xDADCE0, 0xDADCE0, 0xB4B9C0});
      }
    }
    endBand();
  }
}

// ---- clock and weather ----
// Sun glow and clouds for drawSkyDecor(): like its rings, but fading evenly.
void softGlow(int cx, int cy, int rx, int ry, uint32_t hex, float alpha) {
  uint16_t c = c565(hex);
  for (int y = max(cy - ry, bandY); y < min(cy + ry, bandY + bandHeight); y++) {
    float dy = (y - cy) / float(ry), dy2 = dy * dy;
    uint16_t *row = bandRow(y);
    for (int x = max(cx - rx, 0); x < min(cx + rx, W); x++) {
      float dx = (x - cx) / float(rx), f = 1 - dx * dx - dy2;
      if (f > 0) mixPixel(row + x, c, alpha * f * f * 256, DITHER[y & 3][x & 3] * 16 + 8);
    }
  }
}

// Cloud about 40 px wide around (cx, cy), as one shape so its shadow is even.
static void cloudIcon(float cx, float cy, float k, uint32_t col, int alpha = 256) {
  shape(cx - 20 * k, cy - 17 * k, cx + 22 * k, cy + 13 * k, [=](float x, float y) {
    float d = hypotf(x - cx + 10 * k, y - cy - 3 * k) - 9 * k;
    d = min(d, hypotf(x - cx - k, y - cy + 5 * k) - 11 * k);
    d = min(d, hypotf(x - cx - 12 * k, y - cy - 2 * k) - 9 * k);
    return min(d, strokeDist(x, y, cx - 10 * k, cy + 6 * k, cx + 12 * k, cy + 6 * k, 5.5f * k));
  }, col, alpha);
}
static void sunIcon(float cx, float cy, float r, bool rays) {
  dot(cx, cy + 1.5f, r, 0x000000, 60);
  dot(cx, cy, r, 0xFFB92E);
  dot(cx, cy - 0.7f, r - 1.3f, 0xFFDB66);
  for (int i = 0; rays && i < 8; i++) {
    float a = i * PI / 4, c = cosf(a), s = sinf(a);
    stroke(cx + c * (r + 4), cy + s * (r + 4), cx + c * (r + 8), cy + s * (r + 8), 1.4f, 0xFFD34D);
  }
}
static void moonIcon(float cx, float cy, float r) {
  auto crescent = [=](float x, float y) {
    return max(hypotf(x - cx, y - cy) - r, r * 0.86f - hypotf(x - cx - r * 0.5f, y - cy + r * 0.38f));
  };
  shape(cx - r, cy - r, cx + r, cy + r, crescent, 0xF7F0CE);
}
static void weatherIcon(Kind k, bool day, float cx, float cy) {
  auto cloud = [&](float x, float y, float size, uint32_t col) {
    cloudIcon(x, y + 2, size, 0x000000, 64);
    cloudIcon(x, y, size, col);
  };
  switch (k) {
    case K_CLEAR:
      if (day) sunIcon(cx, cy, 11, true);
      else moonIcon(cx, cy, 15);
      break;
    case K_PARTLY:
      if (day) sunIcon(cx + 9, cy - 8, 10, false);
      else moonIcon(cx + 9, cy - 8, 11);
      cloud(cx - 2, cy + 4, 0.9f, 0xF4F7FA);
      break;
    case K_CLOUDY:
      cloud(cx + 6, cy - 6, 0.75f, 0xC3CEDB);
      cloud(cx - 2, cy + 3, 0.95f, 0xF4F7FA);
      break;
    case K_FOG:
      cloud(cx, cy - 6, 0.85f, 0xF4F7FA);
      for (int i = 0; i < 2; i++) stroke(cx - 15 + i * 5, cy + 11 + i * 6, cx + 11 + i * 5, cy + 11 + i * 6, 1.6f, 0xE3ECF6);
      break;
    case K_STORM:
      cloud(cx, cy - 4, 1, 0xC3CEDB);
      stroke(cx + 3, cy + 6, cx - 3, cy + 13, 1.6f, 0xFFDB66);
      stroke(cx - 3, cy + 13, cx + 4, cy + 13, 1.6f, 0xFFDB66);
      stroke(cx + 4, cy + 13, cx - 2, cy + 21, 1.6f, 0xFFDB66);
      break;
    case K_RAIN:
      cloud(cx, cy - 4, 1, 0xF4F7FA);
      for (int i = 0; i < 3; i++) stroke(cx - 8 + i * 10, cy + 13, cx - 10 + i * 10, cy + 19, 1.3f, 0xBFE0FF);
      break;
    case K_SNOW:
      cloud(cx, cy - 4, 1, 0xF4F7FA);
      for (int i = 0; i < 3; i++) dot(cx - 9 + i * 10, cy + 14 + (i % 2) * 3, 1.8f, WHITE);
      break;
    default: break;
  }
}

void drawClockNew(const Weather &w, time_t now, bool night, float t) {
  Kind k = night ? K_NONE : kindOf(w);
  const Grad black = {0x000000, 0x000000, 0.5f, 0x000000};
  Grad g = night ? black : k == K_NONE ? LINEN : skyFor(k, w.isDay);
  struct tm lt;
  localtime_r(&now, &lt);
  int h12 = lt.tm_hour % 12;
  char hm[8], date[40];
  snprintf(hm, sizeof hm, "%d:%02d", h12 ? h12 : 12, lt.tm_min);
  strftime(date, sizeof date, "%A, %B %e", &lt);
  String dateS = date;
  dateS.replace("  ", " ");
  String st = getStatus();

  String temp = String(w.temp), what = w.text;
  String more = "Feels " + String(w.feels) + "   H " + String(w.high) + "   L " + String(w.low);
  int tempEnd = 86 + smoothWidth(temp, R42);
  const SmoothFont &whatF = fitText(what, W - 28 - tempEnd - 20, {&B16, &B15, &B13, &B12});

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginNew(y0, g, !night && k == K_NONE);
    if (!clockSet()) {
      smoothText(st == "" ? String("Setting the clock") : st, W / 2, 126, WHITE, B20, MIDDLE_AT);
      endBand();
      continue;
    }
    if (night) {  // plain digits; the backlight is turned way down too
      smoothText(hm, W / 2, 128, SECOND, R80, MIDDLE_AT, 0);
      smoothText(dateS, W / 2, 158, MUTED, R17, MIDDLE_AT, 0);
      endBand();
      continue;
    }
    if (k != K_NONE) drawSkyDecor(k, w.isDay, g, t);

    // Time and date straight on the moving sky; a soft shadow keeps them readable on light skies
    smoothGlyphs(hm, W / 2 - smoothWidth(hm, R80) / 2, 76, 0x000000, R80, 70);
    smoothText(hm, W / 2, 74, WHITE, R80, MIDDLE_AT, 110, 0x000000, 1);
    smoothText(dateS, W / 2, 104, WHITE, R17, MIDDLE_AT, 150, 0x000000, 1);

    if (w.ok) {  // weather card
      box(14, 142, W - 28, 72, 10, 0x000000, 64);
      box(14, 140, W - 28, 72, 10, 0x2F4A6B);
      glossBox(15, 141, W - 30, 70, 9, Gloss{0x86ABD4, 0x5F8CC0, 0x5281B8, 0x3F6EA6});
      box(23, 141, W - 46, 1, 0, WHITE, 115);
      weatherIcon(k, w.isDay, 52, 175);
      smoothText(temp, 86, 190, WHITE, R42, LEFT_AT, 90);
      shape(tempEnd + 3, 161, tempEnd + 12, 170,
            [=](float x, float y) { return fabsf(hypotf(x - tempEnd - 7.5f, y - 165.5f) - 3.5f) - 1; }, WHITE);
      smoothText(what, W - 28, 171, WHITE, whatF, RIGHT_AT, 100);
      smoothText(more, W - 28, 193, 0xE3ECF6, R12, RIGHT_AT, 100);
    }
    endBand();
  }
}
