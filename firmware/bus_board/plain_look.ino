// The plain look (LOOK in config.h): white on black, few and large words, one solid
// colour for the leave bar, and the moving weather behind the whole clock screen.
//
// Same data and rules as the other looks. It adds no fonts and uses no extra memory:
// TFT_eSPI's 70 px digits, FreeSans Bold at 24 and 35 px, and the smooth letters in flash.
#include "smooth_draw.h"

static const uint32_t RULE = 0x3C444E, SOFT = 0xC8CED6, WARN = 0xFFC400;
static const GFXfont *const F24 = &FreeSansBold12pt7b, *const F35 = &FreeSansBold18pt7b;  // capitals 17 and 25 px tall
static const int EDGE = 10;  // space left of and right of the text

static void beginPlain(int y0) {
  bandY = y0;
  bandHeight = BAND_H;
  band.fillSprite(TFT_BLACK);
}
static bool onStrip(int top, int bottom) { return bottom > bandY && top < bandY + bandHeight; }
static void fill(int x, int y, int w, int h, uint32_t hex) {
  if (w > 0 && onStrip(y, y + h)) band.fillRect(x, by(y), w, h, c565(hex));
}
static int boldWidth(const String &s, const GFXfont *f) {
  band.setFreeFont(f);
  return band.textWidth(s);
}
static void boldText(const String &s, int x, int y, uint32_t col, const GFXfont *f, uint8_t datum = L_BASELINE) {
  if (onStrip(y - 28, y + 10)) text(s, x, y, col, f, datum);
}
static void plainText(const String &s, int x, int y, uint32_t col, const SmoothFont &f, Align al = LEFT_AT) {
  smoothText(s, x, y, col, f, al, 0);  // no shadow
}
// The 70 px digits are thin, so they're drawn three times, a pixel apart.
static void bigDigits(const String &s, int x, int y, uint32_t col) {
  if (!onStrip(y - 73, y + 2)) return;
  band.setTextFont(8);
  band.setTextColor(c565(col));
  band.setTextDatum(L_BASELINE);
  for (int i = 0; i < 3; i++) band.drawString(s, x + i, by(y));
}
// One line centred on row `mid`, in the largest letters that fit.
static void fitLine(String s, int mid, uint32_t col, bool large) {
  const int maxW = W - 2 * EDGE;
  if (large && boldWidth(s, F35) <= maxW) return boldText(s, EDGE, mid + 12, col, F35);
  if (boldWidth(s, F24) <= maxW) return boldText(s, EDGE, mid + 8, col, F24);
  const SmoothFont &f = fitText(s, maxW, {&B20, &B17, &B15});
  plainText(s, EDGE, mid + 6, col, f);
}
static String hourMin(time_t t) {  // fmtTime() without AM or PM
  String s = fmtTime(t);
  return s.substring(0, s.indexOf(' '));
}

void showMessagePlain(const String &title, const String &detail) {
  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    fitLine(title, 104, WHITE, false);
    fitLine(detail, 134, SOFT, false);
    endBand();
  }
}

// ---- bus times ----
void drawBusPlain(const BusData &b, time_t now, uint32_t ms) {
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

  // The next bus: minutes on the left, clock time and whether it's late on the right
  String big = "--", unit, due, state;
  uint32_t stateCol = WHITE;
  bool far = false;
  if (b.ok && next >= 0) {
    const Departure &d = up[next];
    float mins = minsTo(d);
    far = mins >= 100;  // no room for three digits and the rest: show just the clock time
    if (far) {
      big = hourMin(d.expected);
    } else {
      big = mins < 1 ? "Due" : String((int)floor(mins));
      unit = mins < 1 ? "" : "min";
      due = hourMin(d.expected);
      int diff = d.realtime ? lround((d.expected - d.scheduled) / 60.0) : 0;
      if (offline) state = "Offline";
      else if (!d.realtime) state = "Scheduled";
      else if (diff >= 2) state = String(diff) + " min late";
      else if (diff <= -2) state = String(-diff) + " min early";
      else state = "On time";
      if (offline || abs(diff) >= 2) stateCol = WARN;
    }
  }

  // The "when do I leave?" bar
  uint32_t bar = 0x2A3038, ink = WHITE;
  String msg;
  if (!b.ok || !clockSet()) {
    msg = st == "" ? "Loading" : st;
  } else if (offline && (far || next < 0)) {
    msg = st == "" ? "Offline" : st;
  } else if (next < 0) {
    msg = "No buses soon";
  } else if (target < 0 || minsTo(up[target]) > SOON_WINDOW_MIN) {
    if (target != next) msg = "Too late to catch";  // and nothing soon after it
    else msg = !far ? "No rush" : sameDay(up[next].expected, now) ? "First bus today" : "First bus tomorrow";
  } else {
    int leaveIn = floor(minsTo(up[target]) - WALK_MIN);
    if (leaveIn <= 1) bar = (ms / 500) % 2 ? 0x8F1719 : 0xD3222A;
    else if (leaveIn <= 5) bar = WARN, ink = 0x000000;
    else bar = 0x0F7A43;
    msg = leaveIn <= 1 ? String("Leave now") : "Leave in " + String(leaveIn) + " min";
    if (target != next) msg += " for " + hourMin(up[target].expected);  // too late for the next one
  }

  String clockS = clockSet() ? hourMin(now) : "", dest = b.dest != "" ? b.dest : "Bus times";
  int badgeW = b.route != "" ? smoothWidth(b.route, B20) + 2 * EDGE : 0;
  const SmoothFont &destF = fitText(dest, W - badgeW - 3 * EDGE - smoothWidth(clockS, B20), {&B20, &B17, &B15});

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    fill(0, 0, badgeW, 34, b.routeColor);
    plainText(b.route, EDGE, 24, b.routeText, B20);
    plainText(dest, badgeW + EDGE, 24, WHITE, destF);
    plainText(clockS, W - EDGE, 24, WHITE, B20, RIGHT_AT);

    if (big == "Due") {
      plainText(big, 8, 119, WHITE, B62);
    } else {
      bigDigits(big, 7, 119, WHITE);
      if (unit != "") boldText(unit, 7 + 55 * big.length() + 9, 119, WHITE, F24);  // each digit is 55 px wide
    }
    boldText(due, W - EDGE, 78, WHITE, F35, R_BASELINE);
    plainText(state, W - EDGE, 119, stateCol, B20, RIGHT_AT);

    // The two after it
    int row = 0;
    for (int i = 0; i < n && row < 2; i++) {
      if (i == next) continue;
      const Departure &d = up[i];
      int y = 133 + row++ * 30;
      fill(0, y, W, 1, RULE);
      String left = d.cancelled ? String("Cancelled") : minsTo(d) <= SOON_WINDOW_MIN ? String(max(0, (int)floor(minsTo(d)))) + " min" :
                    String(sameDay(d.expected, now) ? "Later today" : "Tomorrow");
      String at = hourMin(d.expected);
      boldText(left, EDGE, y + 24, d.cancelled ? 0xFF8A84 : WHITE, F24);
      boldText(at, W - EDGE, y + 24, d.cancelled ? MUTED : WHITE, F24, R_BASELINE);
      if (d.cancelled) fill(W - EDGE - boldWidth(at, F24), y + 15, boldWidth(at, F24), 2, MUTED);
    }

    fill(0, 193, W, 47, bar);
    fitLine(msg, 217, ink, true);
    endBand();
  }
}

// ---- now playing ----
static const int PLAIN_ART_Y = 34, PLAIN_INFO_X = ART + 10;

static void drawArtPlain(bool dim) {
  for (int y = max(PLAIN_ART_Y, bandY); y < min(PLAIN_ART_Y + ART, bandY + bandHeight); y++) {
    const uint16_t *from = &artBuf[(y - PLAIN_ART_Y) * ART];
    uint16_t *row = bandRow(y);
    if (dim) for (int i = 0; i < ART; i++) mixPixel(row + i, from[i], 141);  // paused: 55%
    else for (int i = 0; i < ART; i++) row[i] = swap16(from[i]);
  }
}
static void drawNoArtPlain() {
  fill(0, PLAIN_ART_Y, ART, ART, 0x1D232A);
  const float x = 50, y = PLAIN_ART_Y + 96;  // two joined notes
  dot(x - 7, y, 9, RULE);
  dot(x + 33, y - 8, 9, RULE);
  stroke(x, y, x, y - 50, 2, RULE);
  stroke(x + 40, y - 8, x + 40, y - 58, 2, RULE);
  stroke(x + 1, y - 48, x + 39, y - 56, 4, RULE);
}

void drawMusicPlain(const Track &t, time_t now) {
  const bool idle = !t.active, paused = t.active && !t.playing;
  const int infoW = W - PLAIN_INFO_X - EDGE;

  String title[3], artist[2], next[1];
  int nArtist = 0, nNext = 0;
  wrapMeasure = [](const String &s) { return boldWidth(s, F24); };
  wrapBold = true;
  int nTitle = wrapText(t.error != "" ? String("Spotify needs reconnecting") : !idle ? cleanText(t.title) :
                        String(t.ok ? "Nothing playing" : "Checking Spotify"), infoW, 3, title);
  wrapBold = false;
  wrapMeasure = [](const String &s) { return smoothWidth(s, R17); };
  if (t.error != "") nArtist = wrapText("Run spotify_login.py on the PC", infoW, 2, artist);
  else if (!idle) nArtist = wrapText(cleanText(t.artist), infoW, 2, artist);
  const int nextX = EDGE + smoothWidth("Next", R17) + 10;
  if (!idle) {
    wrapMeasure = [](const String &s) { return smoothWidth(s, B20); };
    wrapBold = true;
    int who = t.next.indexOf("  -  ");  // there's only room for the title
    nNext = wrapText(cleanText(who > 0 ? t.next.substring(0, who) : t.next), W - EDGE - nextX, 1, next);
    wrapBold = false;
  }
  wrapMeasure = nullptr;
  uint32_t pos = trackPosition(t);

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    plainText(idle ? "Music" : paused ? "Paused" : "Playing", EDGE, 24, paused ? WARN : WHITE, B20);
    if (clockSet()) plainText(hourMin(now), W - EDGE, 24, WHITE, B20, RIGHT_AT);

    if (t.hasArt && !idle && !artDecoding) drawArtPlain(paused);
    else drawNoArtPlain();

    int y = 57;
    for (int i = 0; i < nTitle; i++, y += 27) {
      if (isWideText(title[i])) drawWide(title[i], PLAIN_INFO_X, y, WHITE, true);
      else boldText(title[i], PLAIN_INFO_X, y, WHITE, F24);
    }
    for (int i = 0; i < nArtist; i++, y += 22) {
      if (isWideText(artist[i])) drawWide(artist[i], PLAIN_INFO_X, y, WHITE, false);
      else plainText(artist[i], PLAIN_INFO_X, y, WHITE, R17);
    }

    if (!idle) {
      fill(0, 180, W, 8, RULE);
      if (t.duration) fill(0, 180, (uint64_t)W * pos / t.duration, 8, paused ? SOFT : WHITE);
      plainText(fmtDur(pos), EDGE, 205, WHITE, B16);
      plainText(fmtDur(t.duration), W - EDGE, 205, WHITE, B16, RIGHT_AT);
      if (nNext) {
        plainText("Next", EDGE, 231, SOFT, R17);
        if (isWideText(next[0])) drawWide(next[0], nextX, 231, WHITE, true);
        else plainText(next[0], nextX, 231, WHITE, B20);
      }
    }
    endBand();
  }
}

// ---- clock and weather ----
// Skies dark enough for white letters anywhere on the screen.
static Grad plainSky(Kind k, bool day) {
  auto fade = [](uint32_t top, uint32_t bottom) { return Grad{top, lerpHex(top, bottom, 0.5f), 0.5f, bottom}; };
  switch (k) {
    case K_CLEAR: case K_PARTLY: return day ? fade(0x1A5290, 0x225F9F) : fade(0x050914, 0x18254A);
    case K_CLOUDY: return day ? fade(0x36404B, 0x505B68) : fade(0x14181E, 0x2A313B);
    case K_FOG: return day ? fade(0x47505A, 0x5E6873) : fade(0x1D2228, 0x3A4049);
    case K_RAIN: return fade(0x1B2530, 0x30414F);
    case K_STORM: return fade(0x0F131B, 0x252D3C);
    case K_SNOW: return day ? fade(0x33475E, 0x4A6078) : fade(0x141B26, 0x2A3648);
    default: return fade(0x000000, 0x000000);
  }
}

static void plainWeather(Kind k, bool day, const Grad &g, float t) {
  if (k == K_CLEAR && day) softGlow(300, 10, 120, 120, 0xFFE296, 0.35f);  // the sun
  if (k == K_PARTLY || k == K_CLOUDY) {
    // Drifting clouds. The brighter ones pass behind the big time, not the small lines.
    static const struct { int16_t x, y, rx, ry; float alpha; } CLOUDS[] = {
        {70, 30, 71, 22, .32f}, {236, 70, 78, 22, .28f}, {120, 141, 68, 17, .26f}, {262, 146, 65, 15, .2f}, {90, 236, 82, 17, .2f}};
    const float bright = !day ? 0.45f : k == K_CLOUDY ? 0.7f : 1;
    const int shift = (int)(t * 5) % W;
    for (const auto &c : CLOUDS)
      for (int x = c.x - shift; x < W + c.rx; x += W)
        if (x > -c.rx) softGlow(x, c.y, c.rx, c.ry, 0xFFFFFF, c.alpha * bright);
  }
  if (k == K_PARTLY && !day) drawSkyDecor(K_CLEAR, day, g, t);  // stars
  else if (k != K_PARTLY && k != K_CLOUDY && !(k == K_CLEAR && day)) drawSkyDecor(k, day, g, t);
}

// Icons on a 48 px grid whose top left corner is (x0, y0).
static void plainCloud(float x0, float y0, float k, uint32_t col) {
  shape(x0 + 4 * k, y0 + 9 * k, x0 + 44 * k, y0 + 38 * k, [=](float x, float y) {
    x = (x - x0) / k, y = (y - y0) / k;
    float d = min(hypotf(x - 13, y - 29) - 9, hypotf(x - 24, y - 21) - 12);
    d = min(d, hypotf(x - 36, y - 30) - 8);
    return k * min(d, max(fabsf(x - 24.5f) - 11.5f, fabsf(y - 32) - 6));
  }, col);
}
static void plainSun(float cx, float cy, float r, float from, float to, float half) {
  dot(cx, cy, r, 0xFFD34D);
  for (int i = 0; i < 8; i++) {
    float c = cosf(i * PI / 4), s = sinf(i * PI / 4);
    stroke(cx + c * from, cy + s * from, cx + c * to, cy + s * to, half, 0xFFD34D);
  }
}
static void plainMoon(float cx, float cy, float k) {
  // A disc with a slightly smaller one cut out of its upper right, which leaves a slim crescent.
  shape(cx - 18 * k, cy - 18 * k, cx + 18 * k, cy + 18 * k, [=](float x, float y) {
    return max(hypotf(x - cx, y - cy) - 18 * k, 15 * k - hypotf(x - cx - 6.06f * k, y - cy + 3.5f * k));
  }, 0xF2EDC8);
}
static void plainBolt(float x0, float y0) {
  // Triangles, corners listed anticlockwise: inside one, the distance past every edge is negative.
  auto tri = [=](float ax, float ay, float bx, float by_, float cx, float cy) {
    auto edge = [](float x, float y, float px, float py, float qx, float qy) {
      return ((y - py) * (qx - px) - (x - px) * (qy - py)) / hypotf(qx - px, qy - py);
    };
    shape(x0 + min(ax, min(bx, cx)), y0 + min(ay, min(by_, cy)), x0 + max(ax, max(bx, cx)), y0 + max(ay, max(by_, cy)),
          [=](float x, float y) {
            x -= x0, y -= y0;
            return max(edge(x, y, ax, ay, bx, by_), max(edge(x, y, bx, by_, cx, cy), edge(x, y, cx, cy, ax, ay)));
          }, 0xFFD34D);
  };
  tri(25, 25, 14, 39, 22, 39);
  tri(25, 25, 22, 39, 29, 25);
  tri(24, 34, 18, 48, 32, 34);
}
static void plainIcon(Kind k, bool day, int x0, int y0) {
  if (!onStrip(y0, y0 + 48)) return;
  switch (k) {
    case K_CLEAR:
      if (day) plainSun(x0 + 24, y0 + 24, 10, 15, 21, 2);
      else plainMoon(x0 + 26, y0 + 24, 1);
      break;
    case K_PARTLY:
      if (day) plainSun(x0 + 32, y0 + 16, 8, 11, 14, 1.5f);
      else plainMoon(x0 + 33, y0 + 15, 0.8f);
      plainCloud(x0 - 2, y0 + 10, 0.95f, WHITE);
      break;
    case K_CLOUDY:
      plainCloud(x0 + 14, y0, 0.7f, 0x9FAAB6);
      plainCloud(x0 - 2, y0 + 8, 0.95f, WHITE);
      break;
    case K_FOG:
      plainCloud(x0, y0 - 7, 1, WHITE);
      stroke(x0 + 6, y0 + 37, x0 + 36, y0 + 37, 2, WHITE);
      stroke(x0 + 14, y0 + 44, x0 + 42, y0 + 44, 2, WHITE);
      break;
    case K_RAIN:
      plainCloud(x0, y0 - 7, 1, WHITE);
      for (int i = 0; i < 3; i++) stroke(x0 + 14 + i * 11, y0 + 37, x0 + 11 + i * 11, y0 + 44, 2, 0x8CC8FF);
      break;
    case K_SNOW:
      plainCloud(x0, y0 - 7, 1, WHITE);
      for (int i = 0; i < 5; i++) dot(x0 + (i < 3 ? 12 + i * 12 : 18 + (i - 3) * 12), y0 + (i < 3 ? 37 : 44), 2.6f, WHITE);
      break;
    case K_STORM:
      plainCloud(x0, y0 - 7, 1, 0xB4BECA);
      plainBolt(x0, y0);
      break;
    default: break;
  }
}

void drawClockPlain(const Weather &w, time_t now, bool night, float t) {
  const Kind k = night ? K_NONE : kindOf(w);
  const Grad g = plainSky(k, w.isDay);
  struct tm lt;
  localtime_r(&now, &lt);
  char date[40];
  strftime(date, sizeof date, "%A, %B %e", &lt);
  String dateS = date, hm = hourMin(now), st = getStatus();
  dateS.replace("  ", " ");

  String temp = String(w.temp), what[2];
  const int tempX = EDGE + 48 + 8, tempEnd = tempX + smoothWidth(temp, B62), whatX = tempEnd + 28;
  wrapMeasure = [](const String &s) { return smoothWidth(s, B20); };
  const int nWhat = wrapText(w.text, W - EDGE - whatX, 2, what);
  wrapMeasure = nullptr;

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    if (!clockSet()) {
      fitLine(st == "" ? String("Setting the clock") : st, 120, WHITE, false);
      endBand();
      continue;
    }
    if (night) {  // the backlight is turned way down too
      bigDigits(hm, 7, 138, SECOND);
      fitLine(dateS, 166, MUTED, false);
      endBand();
      continue;
    }
    if (k != K_NONE) {
      smoothBackground(g, false);
      plainWeather(k, w.isDay, g, t);
    }
    bigDigits(hm, 7, 92, WHITE);
    fitLine(dateS, 121, WHITE, false);

    if (w.ok) {
      plainIcon(k, w.isDay, EDGE, 144);
      plainText(temp, tempX, 190, WHITE, B62);
      shape(tempEnd + 2, 146, tempEnd + 18, 162,
            [=](float x, float y) { return fabsf(hypotf(x - tempEnd - 10, y - 154) - 6) - 2; }, WHITE);  // the degree sign
      for (int i = 0; i < nWhat; i++) plainText(what[i], whatX, 175 - (nWhat - 1) * 12 + i * 23, WHITE, B20);
      plainText("High " + String(w.high) + "  Low " + String(w.low), EDGE, 222, WHITE, B20);
      plainText("Feels " + String(w.feels), W - EDGE, 222, WHITE, B20, RIGHT_AT);
    }
    endBand();
  }
}
