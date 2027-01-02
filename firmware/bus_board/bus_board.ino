// ETS bus board for the ELEGOO 2.8" ESP32 display (E32R28T).
//
// The same screens as the web mock (static/), drawn on the board:
//   - Bus times: next bus countdown, the next three, and a "when to leave" bar
//   - Clock: time, date and Edmonton weather over a background for the weather
//   - Now Playing: what's on Spotify (music.ino), when something is playing
//   - Night: the clock, dimmed
//   - Timer (timer_screen.ino): type a time and count it down
//   - Home (screen_home.ino): an icon for each of the others
// Screens switch by time of day (config.h). A tap goes to the home screen, and a tap there
// opens an app, which stays open (screens.h). A timer that's on keeps its screen.
//
// Data comes from the cloud server (API_BASE) over HTTPS, fetched on the
// other CPU core so drawing never stalls. Updates can go over Wi-Fi (OTA).

#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <TJpg_Decoder.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <XPT2046_Touchscreen.h>
#include <time.h>
#include <esp_core_dump.h>

#include "body_reader.h"
#include "certs.h"
#include "config.h"
#include "countdown.h"
#include "secrets.h"
#include "types.h"

#pragma GCC optimize("O2")  // Arduino builds for size; drawing needs the speed, and there's flash to spare

#ifndef SPOTIFY_CLIENT_ID  // no Spotify sign-in yet: the music screen stays off
#define SPOTIFY_CLIENT_ID ""
#endif
#ifndef SPOTIFY_REFRESH_TOKEN
#define SPOTIFY_REFRESH_TOKEN ""
#endif

// ------------------------------------------------------------- hardware --
const int W = 320, H = 240;
const int BL_PIN = 21;
TFT_eSPI tft;
TFT_eSprite band(&tft);  // one strip of the screen, drawn off-screen then pushed
const int BAND_H = 40;  // 320x40 strip: 25 KB, leaves room for HTTPS
SPIClass touchSpi(VSPI);
XPT2046_Touchscreen touch(33, 36);  // CS, IRQ

// --------------------------------------------------------------- colours --
uint16_t c565(uint32_t hex) { return tft.color565(hex >> 16, (hex >> 8) & 255, hex & 255); }
uint32_t lerpHex(uint32_t a, uint32_t b, float t) {
  t = constrain(t, 0.f, 1.f);
  int r = ((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t);
  int g = ((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t);
  int bl = (a & 255) + (((int)(b & 255) - (int)(a & 255)) * t);
  return (r << 16) | (g << 8) | bl;
}

const uint32_t INK = 0xF4F6F8, MUTED = 0x8A94A0, SECOND = 0xC9D1D9, LABEL = 0xA9ADB2;
const uint32_t GO = 0x1F9D55, GO_BG = 0x123D27, READY = 0xE0A800, READY_BG = 0x4A3B05;
const uint32_t GLOW_WHITE = 0xFFD8B0;  // the back LED's warm white
const uint32_t NOW_C = 0xE5383B, NOW_DIM = 0x8F1719, IDLE = 0x2A3038, LIVE_C = 0x1ED760;

const Grad BUS_BG = {0x1C232C, 0x0A0C0F, 0.62f, 0x0A0C0F};
uint32_t gradAt(const Grad &g, int y) {
  float t = y / float(H - 1);
  return t <= g.stop ? lerpHex(g.top, g.mid, t / g.stop) : lerpHex(g.mid, g.bottom, (t - g.stop) / (1 - g.stop));
}

// ------------------------------------------------------------------ data --

// Summary of the last crash, read from the core dump in flash at start-up.
// Decode the addresses with xtensa-esp32-elf-addr2line against that build's .elf.
char lastCrash[360] = "";
void readLastCrash() {
  if (esp_core_dump_image_check() != ESP_OK) return;
  esp_core_dump_summary_t *c = (esp_core_dump_summary_t *)malloc(sizeof(esp_core_dump_summary_t));
  if (c && esp_core_dump_get_summary(c) == ESP_OK) {
    int n = snprintf(lastCrash, sizeof lastCrash, "last crash: task %s, cause %u, pc 0x%08x, build %.8s, backtrace",
                     c->exc_task, (unsigned)c->ex_info.exc_cause, (unsigned)c->exc_pc, (const char *)c->app_elf_sha256);
    for (uint32_t i = 0; i < c->exc_bt_info.depth && i < 16 && n < (int)sizeof lastCrash - 12; i++)
      n += snprintf(lastCrash + n, sizeof lastCrash - n, " 0x%08x", (unsigned)c->exc_bt_info.bt[i]);
  }
  free(c);
}

extern TaskHandle_t loopTaskHandle;  // Arduino's loop task (for the stack check)

// Log to USB serial and to anyone connected on port 23 of the home network
// (e.g. `telnet bus-board.local`), so the board can be checked on the wall.
// Nothing secret is logged.
WiFiServer logServer(23);
WiFiClient logClient;
SemaphoreHandle_t logLock;
void logf(const char *fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  Serial.print(buf);
  if (!logLock) return;
  xSemaphoreTake(logLock, portMAX_DELAY);
  if (logClient && logClient.connected()) logClient.print(buf);
  xSemaphoreGive(logLock);
}
SemaphoreHandle_t dataLock;
BusData busShared;      // written by the fetch task
Weather wxShared;
volatile uint32_t wxCount = 0;  // goes up with each new weather report
volatile bool dataChanged = true;
// The last bus fetch failed (or there's no Wi-Fi), and when one last worked.
// The board keeps showing the old times, marked OFFLINE once they're a minute old.
volatile bool busFailing = false;
volatile uint32_t busOkAt = 0;
const uint32_t OFFLINE_AFTER_MS = 60000;
volatile bool wantBusSoon = true;  // set by the screen logic: fetch often
volatile uint32_t drawMs = 0;      // slowest screen draw since the last diag line
volatile uint32_t musicEvery = 0;  // how often to check Spotify (0 = don't)
// Largest free block of memory, measured while no secure connection is open.
volatile uint32_t freeBlock = UINT32_MAX;
const uint32_t LOW_BLOCK = 32000;  // below this, secure downloads stop fitting

char statusBuf[48] = "Connecting to Wi-Fi";  // shown when there's no data
void setStatus(const String &msg) {
  xSemaphoreTake(dataLock, portMAX_DELAY);
  strlcpy(statusBuf, msg.c_str(), sizeof statusBuf);
  xSemaphoreGive(dataLock);
}
String getStatus() {
  xSemaphoreTake(dataLock, portMAX_DELAY);
  String s = statusBuf;
  xSemaphoreGive(dataLock);
  return s;
}

String fmtTime(time_t t) {
  struct tm lt;
  localtime_r(&t, &lt);
  int h = lt.tm_hour % 12;
  char buf[16];
  snprintf(buf, sizeof buf, "%d:%02d %s", h ? h : 12, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM");
  return buf;
}
bool sameDay(time_t a, time_t b) {
  struct tm x, y;
  localtime_r(&a, &x);
  localtime_r(&b, &y);
  return x.tm_yday == y.tm_yday && x.tm_year == y.tm_year;
}
bool clockSet() { return time(nullptr) > 1700000000; }

String shorten(String s) {
  s.replace("Street", "St");
  s.replace("Road", "Rd");
  s.replace("Avenue", "Ave");
  return s;
}
uint32_t parseHex(const char *s, uint32_t fallback) {
  if (!s || s[0] != '#') return fallback;
  return strtoul(s + 1, nullptr, 16);
}

bool getJson(const String &path, JsonDocument &doc) {
  spotifyClose();  // make room for this connection
  WiFiClientSecure client;
  client.setCACert(ROOT_CAS);
  HTTPClient http;
  http.setTimeout(10000);
  http.setConnectTimeout(10000);
  if (!http.begin(client, String(API_BASE) + path)) return false;
  int code = http.GET();
  if (code != 200) {
    char tlsErr[80] = "";
    client.lastError(tlsErr, sizeof tlsErr);
    // Log the path without its query string, which holds the board key.
    logf("GET %s -> %d (%s) heap %u, largest block %u\n", path.substring(0, path.indexOf('?')).c_str(), code,
                  tlsErr, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    http.end();
    setStatus(code == 403 ? "Board key rejected" : code < 0 ? "Can't reach the server" : "Server error " + String(code));
    return false;
  }
  String body = http.getString();
  http.end();
  DeserializationError err = deserializeJson(doc, body);
  if (err) logf("JSON error: %s\n", err.c_str());
  return !err;
}

bool fetchBus() {
  JsonDocument d;
  if (!getJson(String("/api/departures?direction=") + DIRECTION + "&key=" + BOARD_KEY, d)) return false;
  BusData b;
  b.ok = true;
  JsonObject r = d["route"];
  b.route = (const char *)(r["short_name"] | "");
  b.routeColor = parseHex(r["color"].as<const char *>(), 0xF37727);
  b.routeText = parseHex(r["text_color"].as<const char *>(), 0x000000);
  b.stop = shorten(String((const char *)(d["stop"]["name"] | ""))) + "   #" + (const char *)(d["stop"]["id"] | "");
  String dest = "";
  for (JsonObject x : d["departures"].as<JsonArray>()) {
    if (b.n >= 6) break;
    Departure &dep = b.deps[b.n++];
    dep.expected = x["expected"];
    dep.scheduled = x["scheduled"];
    dep.realtime = x["realtime"];
    dep.cancelled = x["cancelled"];
    if (dest == "") dest = (const char *)(x["headsign"] | "");
  }
  if (dest == "") dest = (const char *)(r["long_name"] | "");
  dest.replace(b.route, "");
  dest.replace("Express", "");
  dest.trim();
  if (LOOK == LOOK_ORIGINAL) dest.toUpperCase();
  xSemaphoreTake(dataLock, portMAX_DELAY);
  if (dest == "" || b.n == 0) dest = busShared.dest;  // keep the last good name
  b.dest = dest;
  busShared = b;
  dataChanged = true;
  xSemaphoreGive(dataLock);
  return true;
}

bool fetchWeather() {
  JsonDocument d;
  if (!getJson(String("/api/weather?key=") + BOARD_KEY, d)) return false;
  if (!d["error"].isNull()) return false;
  Weather w;
  w.ok = true;
  w.temp = d["temp"];
  w.feels = d["feels"];
  w.code = d["code"];
  w.high = d["high"];
  w.low = d["low"];
  w.isDay = d["is_day"];
  w.text = (const char *)(d["text"] | "");
  xSemaphoreTake(dataLock, portMAX_DELAY);
  wxShared = w;
  wxCount = wxCount + 1;
  dataChanged = true;
  xSemaphoreGive(dataLock);
  return true;
}

// Runs on core 0: keeps Wi-Fi up and the data fresh.
void fetchTask(void *) {
  uint32_t lastBus = 0, lastWx = 0, wxEvery = 0, offlineSince = millis();
  bool firstBus = true, firstWx = true;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      busFailing = true;
      spotifyClose();
      setStatus(millis() - offlineSince > 20000 ? String("Can't join ") + WIFI_SSID : String("Connecting to Wi-Fi"));
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    offlineSince = millis();
    if (!clockSet()) {
      setStatus("Setting the clock");
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    uint32_t now = millis();
    uint32_t busEvery = wantBusSoon ? BUS_REFRESH_ACTIVE : BUS_REFRESH_IDLE;
    if (firstBus || now - lastBus >= busEvery) {
      bool ok = fetchBus();
      if (ok) {
        busOkAt = millis();
        setStatus("");
      }
      busFailing = !ok;
      firstBus = false;
      lastBus = millis();
    }
    if (firstWx || now - lastWx >= wxEvery) {
      wxEvery = fetchWeather() ? WEATHER_REFRESH : WEATHER_RETRY;
      firstWx = false;
      lastWx = millis();
    }
    spotifyTick(musicEvery);
    if (freeBlock < LOW_BLOCK) spotifyClose();  // memory is tight: don't hold on to the connection
    static uint32_t lastDiag = 0;
    if (millis() - lastDiag > 30000) {  // diagnostics: stack headroom and art checksum
      lastDiag = millis();
      logf("diag: up %lu min, fetch stack free %u, loop stack free %u, heap %u, largest block %u (%u with Spotify closed), slowest draw %u ms, art sum %08x\n",
           millis() / 60000, (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)uxTaskGetStackHighWaterMark(loopTaskHandle),
           ESP.getFreeHeap(), ESP.getMaxAllocHeap(), (unsigned)freeBlock, (unsigned)drawMs, (unsigned)artChecksum());
      logSpotifyStats();
      drawMs = 0;
    }
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

// --------------------------------------------------------------- drawing --
// Each frame is drawn as horizontal strips into `band`, then pushed, so the
// screen never shows a half-drawn frame.
int bandY = 0, bandHeight = 0;
void beginBand(int y0, int h, const Grad &g) {
  bandY = y0;
  bandHeight = h;
  for (int y = 0; y < h; y++) band.drawFastHLine(0, y, W, c565(gradAt(g, y0 + y)));
}
void endBand() { band.pushSprite(0, bandY, 0, 0, W, bandHeight); }
int by(int screenY) { return screenY - bandY; }  // screen y -> band y

void text(const String &s, int x, int y, uint32_t col, const GFXfont *f, uint8_t datum) {
  band.setFreeFont(f);
  band.setTextColor(c565(col));
  band.setTextDatum(datum);
  band.drawString(s, x, by(y));
}
void degree(int x, int y, int r, uint32_t col) {  // the ° sign, which the fonts lack
  band.drawCircle(x, by(y), r, c565(col));
  if (r > 2) band.drawCircle(x, by(y), r - 1, c565(col));
}

// ---- bus times ----
void drawBus(const BusData &b, time_t now, uint32_t ms) {
  String st = getStatus();
  // Old data from before the server became unreachable: still shown, but not as LIVE.
  bool offline = b.ok && busFailing && ms - busOkAt > OFFLINE_AFTER_MS;
  // Which bus is next, and which can I still catch?
  Departure up[6];
  int n = 0;
  for (int i = 0; i < b.n; i++)
    if ((b.deps[i].expected - now) / 60.0 > -0.5) up[n++] = b.deps[i];
  int next = -1, target = -1;
  for (int i = 0; i < n; i++) {
    if (up[i].cancelled) continue;
    if (next < 0) next = i;
    if (target < 0 && (up[i].expected - now) / 60.0 - WALK_MIN >= -0.25) target = i;
  }

  // Draw the whole screen strip by strip; each strip clips what falls outside it.
  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginBand(y0, BAND_H, BUS_BG);
    // Header + stop
    band.setFreeFont(&FreeSansBold9pt7b);
    int bw = band.textWidth(b.route) + 12;
    band.fillRoundRect(8, by(5), bw, 19, 4, c565(b.routeColor));
    text(b.route, 8 + bw / 2, 15, b.routeText, &FreeSansBold9pt7b, MC_DATUM);
    text(b.dest, 16 + bw, 15, LABEL, &FreeSansBold9pt7b, ML_DATUM);
    if (clockSet()) text(fmtTime(now), W - 8, 15, MUTED, &FreeSans9pt7b, MR_DATUM);
    text(b.stop, 8, 37, SECOND, &FreeSans9pt7b, ML_DATUM);

    // Hero: the next bus. Big number on the left, details to its right.
    // Font 8 digits: 55 px wide, about 53 px tall. Font 6: 27 px wide, 36 tall.
    const int base = 114;  // baseline of the big number
    String sub, tag, note;
    bool tagLive = false;
    int x = 8;
    band.setTextColor(c565(INK));
    band.setTextDatum(L_BASELINE);
    if (!b.ok || next < 0) {
      band.setTextFont(8);
      band.drawString("--", x, by(base));
      x += band.textWidth("--");
      sub = !b.ok ? (st == "" ? "Loading" : st) : offline ? (st == "" ? "Offline" : st) : "No buses soon";
    } else {
      const Departure &d = up[next];
      float mins = (d.expected - now) / 60.0;
      if (mins > SOON_WINDOW_MIN) {  // far off: show the clock time
        String t = fmtTime(d.expected);
        String hm = t.substring(0, t.length() - 3);
        band.setTextFont(6);
        band.drawString(hm, x, by(base));
        x += band.textWidth(hm) + 5;
        text(t.substring(t.length() - 2), x, base, MUTED, &FreeSansBold12pt7b, L_BASELINE);
        band.setFreeFont(&FreeSansBold12pt7b);
        x += band.textWidth("AM");
        sub = sameDay(d.expected, now) ? "First bus today" : "First bus tmrw";
      } else if (mins < 1) {
        text("Due", x, base, INK, &FreeSansBold24pt7b, L_BASELINE);
        band.setFreeFont(&FreeSansBold24pt7b);
        x += band.textWidth("Due");
        sub = "at " + fmtTime(d.expected);
      } else {
        String m = String((int)floor(mins));
        band.setTextFont(8);
        band.drawString(m, x, by(base));
        x += band.textWidth(m) + 6;
        text("min", x, base, MUTED, &FreeSansBold12pt7b, L_BASELINE);
        band.setFreeFont(&FreeSansBold12pt7b);
        x += band.textWidth("min");
        sub = "at " + fmtTime(d.expected);
      }
      if (d.realtime && !offline) {
        int diff = lround((d.expected - d.scheduled) / 60.0);
        if (diff >= 2) note = String(diff) + " late";
        if (diff <= -2) note = String(-diff) + " early";
      }
      tag = offline ? "OFFLINE" : d.realtime ? "LIVE" : "SCHEDULED";
      tagLive = d.realtime && !offline;
    }
    int colX = max(x + 16, 132);
    text(sub, colX, 80, SECOND, &FreeSans9pt7b, ML_DATUM);
    if (tag != "") {
      uint32_t tc = offline ? READY : tagLive ? LIVE_C : MUTED;
      band.fillCircle(colX + 3, by(103), 3, c565(tc));
      text(tag, colX + 12, 103, tc, &FreeSansBold9pt7b, ML_DATUM);
      if (note != "") {
        band.setFreeFont(&FreeSansBold9pt7b);
        text(note, colX + 22 + band.textWidth(tag), 103, READY, &FreeSansBold9pt7b, ML_DATUM);
      }
    }

    // The next three
    int row = 0;
    for (int i = 0; i < n && row < 3; i++) {
      if (i == next) continue;
      int y = 122 + row * 25;
      band.drawFastHLine(8, by(y), W - 16, c565(lerpHex(gradAt(BUS_BG, y), 0xFFFFFF, 0.07f)));
      const Departure &d = up[i];
      float mins = (d.expected - now) / 60.0;
      String left = fmtTime(d.expected) + (sameDay(d.expected, now) ? "" : " tmrw") + (d.cancelled ? "  cancelled" : "");
      uint32_t col = d.cancelled ? MUTED : INK;
      text(left, 8, y + 13, col, &FreeSans9pt7b, ML_DATUM);
      if (d.cancelled) {
        band.setFreeFont(&FreeSans9pt7b);
        band.drawFastHLine(8, by(y + 13), band.textWidth(fmtTime(d.expected)), c565(MUTED));
      } else if (mins <= SOON_WINDOW_MIN) {
        text(String((int)floor(mins)) + " min", W - 8, y + 13, MUTED, &FreeSans9pt7b, MR_DATUM);
      }
      row++;
    }

    // The "when do I leave?" bar
    uint32_t bg = IDLE, fill = IDLE, fg = INK;
    float frac = 0;
    String msg;
    if (!b.ok || !clockSet()) {
      msg = st == "" ? "Loading" : st;
    } else if (target < 0 || (up[target].expected - now) / 60.0 > SOON_WINDOW_MIN) {
      msg = "No rush";
    } else {
      int leaveIn = floor((up[target].expected - now) / 60.0 - WALK_MIN);
      frac = constrain((20 - leaveIn) / 20.0, 0.04, 1.0);
      String missed = target != next ? "Missed " + fmtTime(up[next].expected) + ", " : "";
      if (leaveIn <= 1) {
        bool flash = (ms / 500) % 2;
        bg = fill = flash ? NOW_DIM : NOW_C;
        frac = 1;
        msg = missed + "LEAVE NOW";
      } else if (leaveIn <= 5) {
        bg = READY_BG, fill = READY, fg = 0x1A1400;
        msg = missed + (missed == "" ? "Get ready, leave in " : "leave in ") + String(leaveIn) + " min";
      } else {
        bg = GO_BG, fill = GO;
        msg = missed + (missed == "" ? "Leave in " : "leave in ") + String(leaveIn) + " min";
      }
    }
    int bx = 8, byy = 202, bwid = W - 16, bh = 30;
    band.fillRoundRect(bx, by(byy), bwid, bh, 6, c565(bg));
    if (frac > 0) {
      int fw = max(12, (int)(bwid * frac));
      band.fillRoundRect(bx, by(byy), fw, bh, 6, c565(fill));
      if (fw < bwid - 6) band.fillRect(bx + fw - 6, by(byy), 6, bh, c565(fill));  // square right edge
    }
    text(msg, W / 2, byy + bh / 2, fg, &FreeSansBold9pt7b, MC_DATUM);
    endBand();
  }
}

// ---- clock and weather ----
Kind kindOf(const Weather &w) {
  if (!w.ok) return K_NONE;
  int c = w.code;
  if (c <= 1) return K_CLEAR;
  if (c == 2) return K_PARTLY;
  if (c == 3) return K_CLOUDY;
  if (c == 45 || c == 48) return K_FOG;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return K_SNOW;
  if (c >= 95) return K_STORM;
  return K_RAIN;
}

Grad skyFor(Kind k, bool day) {
  switch (k) {
    case K_CLEAR: case K_PARTLY:
      return day ? Grad{0x17508F, 0x2F74B8, 0.6f, 0x5D9CD4} : Grad{0x050914, 0x0D1630, 0.7f, 0x18254A};
    case K_CLOUDY: return day ? Grad{0x36404B, 0x4B5561, 0.6f, 0x5C6672} : Grad{0x14181E, 0x20262F, 0.6f, 0x2A313B};
    case K_FOG: return day ? Grad{0x4F5862, 0x6D7681, 0.6f, 0x848C96} : Grad{0x1D2228, 0x2D333B, 0.6f, 0x3A4049};
    case K_RAIN: return Grad{0x1B2530, 0x2A3846, 0.6f, 0x34465A};
    case K_STORM: return Grad{0x0F131B, 0x1B212D, 0.6f, 0x252D3C};
    case K_SNOW: return day ? Grad{0x4B5D72, 0x6A7E94, 0.6f, 0x8597AB} : Grad{0x141B26, 0x222C3B, 0.6f, 0x2E3A4C};
    default: return BUS_BG;
  }
}

uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
  return x;
}

// Soft blob: concentric ellipses fading out (alpha 0..1 at the centre).
void blob(const Grad &g, int cx, int cy, int rx, int ry, uint32_t col, float alpha) {
  for (int i = 8; i >= 1; i--) {
    float f = i / 8.0f;
    int y = cy;
    uint32_t c = lerpHex(gradAt(g, y), col, alpha * (1 - f) * 1.2f);
    band.fillEllipse(cx, by(cy), rx * f, ry * f, c565(c));
  }
}

void drawSkyDecor(Kind k, bool day, const Grad &g, float t) {
  if ((k == K_CLEAR || k == K_PARTLY) && day) {
    if (LOOK == LOOK_NEW) softGlow(282, 19, 125, 125, 0xFFE296, 0.6f);
    else for (int r = 110; r > 0; r -= 6) {  // sun glow, top right
      float a = 0.55f * (1 - r / 110.0f);
      band.fillCircle(282, by(19), r, c565(lerpHex(gradAt(g, 19 + r / 2), 0xFFE296, a)));
    }
  }
  if ((k == K_CLEAR || k == K_PARTLY) && !day) {  // stars
    static const uint8_t sx[] = {12, 27, 41, 58, 69, 83, 91, 7, 35, 50, 76, 18};
    static const uint8_t sy[] = {18, 62, 9, 33, 78, 22, 55, 84, 90, 70, 44, 40};
    for (int i = 0; i < 12; i++) {
      float tw = 0.55f + 0.45f * sinf(t * 0.6f + i);
      int x = sx[i] * W / 100, y = sy[i] * H / 100;
      band.drawPixel(x, by(y), c565(lerpHex(gradAt(g, y), 0xFFFFFF, tw)));
      if (i % 3 == 0) band.drawPixel(x + 1, by(y), c565(lerpHex(gradAt(g, y), 0xDFE8FF, tw * 0.6f)));
    }
  }
  if (k == K_PARTLY || k == K_CLOUDY) {  // drifting clouds
    float a = k == K_CLOUDY ? 0.18f : (day ? 0.45f : 0.15f);
    // The new theme spreads them out, so they also show around the weather card.
    static const int cysTop[] = {52, 29, 72, 38}, cysSpread[] = {36, 126, 70, 226};
    const int *cys = LOOK == LOOK_NEW ? cysSpread : cysTop;
    static const int cxs[] = {40, 120, 200, 275}, rxs[] = {70, 90, 60, 80}, rys[] = {22, 26, 18, 24};
    int shift = (int)(t * 3) % (W * 2);
    for (int i = 0; i < 4; i++) {
      int x = ((cxs[i] * 2 - shift) % (W * 2) + W * 2) % (W * 2) - 80;
      if (LOOK == LOOK_NEW) softGlow(x, cys[i], rxs[i], rys[i], 0xFFFFFF, a * 1.2f);
      else blob(g, x, cys[i], rxs[i], rys[i], 0xFFFFFF, a);
    }
  }
  if (k == K_FOG) {
    for (int y = 30; y < H; y += 46) {
      for (int dy = -8; dy <= 8; dy++) {
        float a = 0.1f * (1 - abs(dy) / 9.0f);
        band.drawFastHLine(0, by(y + dy), W, c565(lerpHex(gradAt(g, y + dy), 0xFFFFFF, a)));
      }
    }
  }
  if (k == K_RAIN || k == K_STORM) {
    for (int i = 0; i < 46; i++) {
      uint32_t h = hash32(i * 7 + 1);
      float speed = 200 + (h % 80);
      int x0 = h % (W + 60);
      float y = fmodf((h >> 8) % (H + 20) + t * speed, H + 20) - 10;
      int x = x0 - (int)(y * 0.21f);
      uint32_t c = lerpHex(gradAt(g, (int)y), 0xBED7F0, 0.45f);
      band.drawLine(x, by((int)y), x + 2, by((int)y + 8), c565(c));
    }
  }
  if (k == K_SNOW) {
    for (int i = 0; i < 42; i++) {
      uint32_t h = hash32(i * 13 + 5);
      float speed = 12 + (h % 18);
      float y = fmodf((h >> 8) % (H + 10) + t * speed, H + 10) - 5;
      int x = (h % W) + (int)(sinf(t * 0.8f + i) * 4);
      float a = 0.6f + (h % 40) / 100.0f;
      if (LOOK == LOOK_PLAIN) a *= 0.8f;  // dimmer than the letters it falls behind
      uint16_t c = c565(lerpHex(gradAt(g, (int)y), 0xFFFFFF, a));
      if (h % 3 == 0) band.fillCircle(x, by((int)y), 1, c);
      else if (LOOK == LOOK_PLAIN) band.fillRect(x, by((int)y), 2, 2, c);
      else band.drawPixel(x, by((int)y), c);
    }
  }
}

// Little weather icons, about 30 px across, centred on (cx, cy).
void cloudShape(int cx, int cy, uint32_t col) {
  uint16_t c = c565(col);
  band.fillCircle(cx - 6, by(cy + 2), 6, c);
  band.fillCircle(cx + 1, by(cy - 3), 8, c);
  band.fillCircle(cx + 9, by(cy + 2), 6, c);
  band.fillRect(cx - 6, by(cy + 2), 16, 7, c);
}
void drawIcon(Kind k, bool day, int cx, int cy, uint32_t bgCol) {
  uint16_t sun = c565(0xFFD34D);
  switch (k) {
    case K_CLEAR:
      if (day) {
        band.fillCircle(cx, by(cy), 7, sun);
        for (int i = 0; i < 8; i++) {
          float a = i * PI / 4;
          band.drawLine(cx + cosf(a) * 10, by(cy + sinf(a) * 10), cx + cosf(a) * 13, by(cy + sinf(a) * 13), sun);
        }
      } else {
        band.fillCircle(cx, by(cy), 9, c565(0xF2EDC8));
        band.fillCircle(cx + 5, by(cy - 4), 8, c565(bgCol));
      }
      break;
    case K_PARTLY:
      if (day) band.fillCircle(cx - 5, by(cy - 5), 7, sun);
      else {
        band.fillCircle(cx - 5, by(cy - 5), 7, c565(0xF2EDC8));
        band.fillCircle(cx - 1, by(cy - 9), 6, c565(bgCol));
      }
      cloudShape(cx + 2, cy + 3, 0xE6EBF0);
      break;
    case K_CLOUDY: cloudShape(cx, cy, 0xD5DCE3); break;
    case K_FOG:
      for (int i = 0; i < 3; i++) band.fillRoundRect(cx - 12 + (i % 2) * 3, by(cy - 7 + i * 6), 22, 3, 1, c565(0xD5DCE3));
      break;
    case K_RAIN: case K_STORM:
      cloudShape(cx, cy - 4, k == K_STORM ? 0x9AA4B0 : 0xD5DCE3);
      if (k == K_STORM) band.fillTriangle(cx + 1, by(cy + 2), cx - 4, by(cy + 11), cx + 2, by(cy + 9), sun);
      else
        for (int i = 0; i < 3; i++) band.drawLine(cx - 6 + i * 6, by(cy + 7), cx - 8 + i * 6, by(cy + 12), c565(0x7FB8F0));
      break;
    case K_SNOW:
      cloudShape(cx, cy - 4, 0xE6EBF0);
      for (int i = 0; i < 3; i++) band.fillCircle(cx - 6 + i * 6, by(cy + 10 + (i % 2) * 2), 1, c565(0xFFFFFF));
      break;
    default: break;
  }
}

void drawClock(const Weather &w, time_t now, bool night, float t) {
  String st = getStatus();
  Kind k = night ? K_NONE : kindOf(w);
  Grad g = night ? Grad{0x000000, 0x000000, 0.5f, 0x000000} : skyFor(k, w.isDay);
  struct tm lt;
  localtime_r(&now, &lt);
  int h12 = lt.tm_hour % 12;
  char hm[8];
  snprintf(hm, sizeof hm, "%d:%02d", h12 ? h12 : 12, lt.tm_min);
  char date[40];
  strftime(date, sizeof date, "%A, %B %e", &lt);
  String dateS = date;
  dateS.replace("  ", " ");
  bool hasWx = !night && w.ok;
  int base = hasWx ? 100 : 128;  // baseline of the big time (digits ~53 px tall)

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginBand(y0, BAND_H, g);
    if (k != K_NONE) drawSkyDecor(k, w.isDay, g, t);
    if (!clockSet()) {
      text(st == "" ? "Setting the clock" : st, W / 2, H / 2, INK, &FreeSansBold12pt7b, MC_DATUM);
      endBand();
      continue;
    }
    // time + AM/PM, centred together
    band.setTextFont(8);
    int tw = band.textWidth(hm);
    band.setFreeFont(&FreeSansBold12pt7b);
    int aw = band.textWidth(lt.tm_hour < 12 ? "AM" : "PM");
    int x = (W - tw - 6 - aw) / 2;
    band.setTextFont(8);
    band.setTextDatum(L_BASELINE);
    band.setTextColor(c565(night ? SECOND : INK));
    band.drawString(hm, x, by(base));
    text(lt.tm_hour < 12 ? "AM" : "PM", x + tw + 6, base, night ? MUTED : 0xD8DDE2, &FreeSansBold12pt7b, L_BASELINE);
    text(dateS, W / 2, base + 28, night ? MUTED : 0xE3E7EB, &FreeSans12pt7b, MC_DATUM);

    if (hasWx) {
      int wy = base + 82;  // centre line of the weather row
      String temp = String(w.temp);
      band.setFreeFont(&FreeSansBold18pt7b);
      int tempW = band.textWidth(temp);
      String l1 = w.text;
      String l2 = "Feels " + String(w.feels) + "   H " + String(w.high) + "  L " + String(w.low);
      band.setFreeFont(&FreeSans9pt7b);
      int lw = max(band.textWidth(l1), band.textWidth(l2));
      int rowW = 30 + 10 + tempW + 10 + 10 + lw;
      int rx = (W - rowW) / 2;
      drawIcon(k, w.isDay, rx + 15, wy, gradAt(g, wy));
      text(temp, rx + 40, wy + 12, INK, &FreeSansBold18pt7b, L_BASELINE);
      degree(rx + 40 + tempW + 5, wy - 10, 3, INK);
      text(l1, rx + 40 + tempW + 20, wy - 8, INK, &FreeSans9pt7b, ML_DATUM);
      text(l2, rx + 40 + tempW + 20, wy + 10, 0xE3E7EB, &FreeSans9pt7b, ML_DATUM);
    }
    endBand();
  }
}

// ---------------------------------------------------------------- screens --
Navigator navigator;
bool musicShowing = false;  // something is playing (or was paused under a minute ago)
bool redraw = false;  // something else was drawn over the screen
Countdown countdown;  // the timer

bool inWindow(int minute, int from, int to) {
  return from <= to ? (minute >= from && minute < to) : (minute >= from || minute < to);
}
Screen autoScreen(time_t now) {
  if (!clockSet()) return S_BUS;
  struct tm lt;
  localtime_r(&now, &lt);
  int minute = lt.tm_hour * 60 + lt.tm_min;
  bool weekend = lt.tm_wday == 0 || lt.tm_wday == 6;
  if (inWindow(minute, BUS_FROM, BUS_TO) && !(BUS_WEEKDAYS_ONLY && weekend)) return S_BUS;
  if (musicShowing) return S_MUSIC;  // playing music beats the night clock
  bool weekendEve = lt.tm_wday == 5 || lt.tm_wday == 6;  // Friday or Saturday evening
  if (minute >= (weekendEve ? NIGHT_FROM_WEEKEND : NIGHT_FROM) ||
      minute < (weekend ? NIGHT_TO_WEEKEND : NIGHT_TO)) return S_NIGHT;
  return S_CLOCK;
}
Screen currentScreen(time_t now) {
  if (countdown.on()) return S_TIMER;  // running, paused or flashing: stay until it's stopped
  return navigator.current(autoScreen(now), millis());
}
bool busSoon(time_t now) {  // fetch often around the bus window
  struct tm lt;
  localtime_r(&now, &lt);
  int minute = lt.tm_hour * 60 + lt.tm_min;
  bool weekend = lt.tm_wday == 0 || lt.tm_wday == 6;
  if (BUS_WEEKDAYS_ONLY && weekend) return false;
  return inWindow(minute, BUS_FROM - 15, BUS_TO);
}

void handleTouch(time_t now) {
  static TapDetector taps;
  if (!taps.update(touch.touched(), millis())) return;
  delay(10);  // let the finger settle: the first reading of a press can be off
  TS_Point p = touch.getPoint();
  int x = toPixel(p.x, TOUCH_X_MIN, TOUCH_X_MAX, W), y = toPixel(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, H);
  logf("tap at %d,%d (raw %d,%d)\n", x, y, p.x, p.y);

  // On the home screen a tap opens an app; anywhere else it goes home, after the timer's buttons.
  Screen cur = currentScreen(now), to = cur == S_HOME ? appAt(x, y, spotifyEnabled()) : S_HOME;
  char key = cur == S_TIMER ? countdown.hit(x, y) : 'H';
  if (key == 'H') navigator.open(to, autoScreen(now), millis());
  else if (key) countdown.press(key, millis());
  redraw = true;
}

void setBrightness(uint8_t level) {
  static int current = -1;
  if (current == level) return;
  current = level;
  ledcWrite(BL_PIN, level);
}

void showMessage(const String &title, const String &detail) {
  if (LOOK == LOOK_PLAIN) return showMessagePlain(title, detail);
  if (LOOK == LOOK_NEW) return showMessageNew(title, detail);
  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginBand(y0, BAND_H, BUS_BG);
    text(title, W / 2, 108, INK, &FreeSansBold12pt7b, MC_DATUM);
    text(detail, W / 2, 136, MUTED, &FreeSans9pt7b, MC_DATUM);
    endBand();
  }
}

// ------------------------------------------------------------------ main --
void setup() {
  Serial.begin(115200);
  logLock = xSemaphoreCreateMutex();
  readLastCrash();
  tft.init();
  tft.setRotation(ROTATION);
  tft.fillScreen(TFT_BLACK);
  ledcAttach(BL_PIN, 12000, 8);
  setBrightness(BRIGHTNESS_DAY);
  glowBegin();
  band.setColorDepth(16);
  band.setSwapBytes(true);  // album art comes in as plain RGB565
  if (!band.createSprite(W, BAND_H)) logf("sprite alloc failed\n");

  touchSpi.begin(25, 39, 32, 33);  // CLK, MISO, MOSI, CS
  touch.begin(touchSpi);
  touch.setRotation(ROTATION);

  dataLock = xSemaphoreCreateMutex();
  spotifyBegin();
  showMessage("Connecting to Wi-Fi", WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.setHostname("bus-board");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // Time servers by address (Google's fixed time.google.com addresses), not by
  // name: an SNTP name lookup running while an HTTPS request looks up its own
  // server trips a lock check in the ESP32 network stack and restarts the board.
  configTzTime(TZ_INFO, "216.239.35.0", "216.239.35.4", "216.239.35.8");

  ArduinoOTA.setHostname("bus-board");
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { showMessage("Updating", "Don't unplug the board"); });
  ArduinoOTA.onError([](ota_error_t) { redraw = true; });  // take the message off again
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int last = -1;
    int pct = done * 100 / total;
    if (pct != last && pct % 5 == 0) {
      last = pct;
      tft.fillRect(40, 160, 240 * pct / 100, 6, c565(GO));
    }
  });
  ArduinoOTA.begin();

  xTaskCreatePinnedToCore(fetchTask, "fetch", 16384, nullptr, 1, nullptr, 0);
  logf("bus board started, heap %u, largest block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// True if nothing on this screen moves, so it only changes when the minute does.
bool isStill(Screen s, const Weather &w) {
  if (!clockSet()) return false;
  if (s == S_NIGHT || s == S_HOME) return true;
  Kind k = kindOf(w);
  return s == S_CLOCK && (k == K_NONE || k == K_FOG || (k == K_CLEAR && w.isDay));
}
uint32_t frameEvery(Screen s, const Weather &w, const Track &t) {
  if (s == S_BUS) return 500;  // the countdown and the LEAVE NOW flash
  if (s == S_MUSIC) return t.playing ? (LOOK == LOOK_ORIGINAL ? 200 : 500) : 1000;  // level bars and progress
  if (s == S_NIGHT || s == S_HOME) return 1000;
  switch (kindOf(w)) {
    case K_RAIN: case K_STORM: case K_SNOW: return 90;
    case K_PARTLY: case K_CLOUDY: return 250;  // slow drifting clouds
    case K_CLEAR: return w.isDay ? 1000 : 400;  // twinkling stars at night
    default: return 1000;
  }
}

void loop() {
  static Screen lastScreen = S_NIGHT;
  static uint32_t lastDraw = 0, wxCopied = 0, wxDrawn = 0;
  static uint32_t timerDrawn = 0;
  static time_t minuteDrawn = 0;
  static bool loggedIp = false;
  static BusData b;
  static Weather w;
  static Track t;

  if (WiFi.status() == WL_CONNECTED) {
    if (!loggedIp) {
      logf("Wi-Fi connected, IP %s\n", WiFi.localIP().toString().c_str());
      loggedIp = true;
    }
    ArduinoOTA.handle();
    static bool logStarted = false;
    if (!logStarted) logServer.begin(), logStarted = true;
    if (logServer.hasClient()) {
      xSemaphoreTake(logLock, portMAX_DELAY);
      logClient = logServer.accept();
      xSemaphoreGive(logLock);
      static const char *const WHY[] = {"unknown", "power on", "external pin", "software restart", "crash",
                                        "interrupt watchdog", "task watchdog", "watchdog", "deep sleep",
                                        "power dip (brownout)", "SDIO", "USB", "JTAG", "eFuse", "power glitch", "CPU lockup"};
      int why = (int)esp_reset_reason();
      logf("bus board log, up %lu s, last restart: %s\n", millis() / 1000, why < 16 ? WHY[why] : "other");
      if (lastCrash[0]) logf("%s\n", lastCrash);
    }
    if (logClient && logClient.connected() && logClient.available()) {
      String cmd = logClient.readStringUntil('\n');
      cmd.trim();
      if (cmd == "art") dumpArt();
      if (cmd == "led") ledTest();
      if (cmd == "white" || cmd.startsWith("white ")) whiteTest(cmd);
    }
  } else {
    loggedIp = false;
  }

  bool changed = false;
  if (dataChanged) {
    xSemaphoreTake(dataLock, portMAX_DELAY);
    b = busShared;
    w = wxShared;
    wxCopied = wxCount;
    copyTrack(t);
    dataChanged = false;
    xSemaphoreGive(dataLock);
    changed = true;
  }
  musicShowing = t.active && (t.playing || (t.lastPlaying && millis() - t.lastPlaying < 60000));

  time_t now = time(nullptr);
  handleTouch(now);
  countdown.tick(millis());
  Screen s = currentScreen(now);
  if (s != S_TIMER) countdown.fresh = true;  // typing starts over the next time it's opened
  Screen byTime = autoScreen(now);
  wantBusSoon = s == S_BUS || busSoon(now);
  // Check Spotify often on its screen, every 5 s in the day, 10 s at night.
  musicEvery = s == S_MUSIC ? 3000 : (byTime == S_MUSIC || byTime == S_CLOCK) ? 5000 : byTime == S_NIGHT ? 10000 : 0;
  setBrightness(s == S_NIGHT ? BRIGHTNESS_NIGHT : BRIGHTNESS_DAY);
  glowTick(s, b, t, now);

  // Long uptimes slowly fragment memory until secure downloads (album art first)
  // stop fitting. Restart quietly in the night hours when no music or timer is on: once a day
  // at 4 am, or sooner if memory gets too tight and the night clock is showing. Takes a few
  // seconds, and an app that was left open gives way to the clock.
  static uint32_t lowSince = 0;
  if (freeBlock < LOW_BLOCK) { if (!lowSince) lowSince = millis(); } else lowSince = 0;
  if (byTime == S_NIGHT && !countdown.on() && clockSet()) {
    struct tm lt;
    localtime_r(&now, &lt);
    bool daily = lt.tm_hour == 4 && lt.tm_min < 5 && millis() > 6UL * 3600 * 1000;
    bool tight = s == S_NIGHT && lowSince && millis() - lowSince > 120000;
    if (daily || tight) {
      logf("Restarting to free memory (%s)\n", daily ? "daily" : "memory tight");
      delay(200);
      ESP.restart();
    }
  }

  uint32_t ms = millis();
  if (s == S_CLOCK || s == S_NIGHT) changed = wxCopied != wxDrawn;  // new bus times or music don't show here
  if (s == S_HOME) changed = false;  // only the date and time do
  bool due = isStill(s, w) ? now / 60 != minuteDrawn : ms - lastDraw >= frameEvery(s, w, t);
  if (s == S_TIMER) {  // only when the number, the flash or the clock changes
    changed = false;
    due = countdown.shows(ms) != timerDrawn || now / 60 != minuteDrawn;
  }
  if (s != lastScreen) {
    static const char *const NAMES[] = {"bus times", "Now Playing", "clock", "night clock", "timer", "home"};
    logf("screen: %s\n", NAMES[s]);
  }
  if (changed || redraw || due || s != lastScreen) {
    wxDrawn = wxCopied;
    redraw = false;
    timerDrawn = countdown.shows(ms);
    if (s == S_TIMER) {
      drawTimer(now, ms);
    } else if (s == S_HOME) {
      drawHome(now);
    } else if (LOOK == LOOK_PLAIN) {
      if (s == S_BUS) drawBusPlain(b, now, ms);
      else if (s == S_MUSIC) drawMusicPlain(t, now);
      else drawClockPlain(w, now, s == S_NIGHT, ms / 1000.0f);
    } else if (LOOK == LOOK_NEW) {
      if (s == S_BUS) drawBusNew(b, now, ms);
      else if (s == S_MUSIC) drawMusicNew(t, now);
      else drawClockNew(w, now, s == S_NIGHT, ms / 1000.0f);
    } else {
      if (s == S_BUS) drawBus(b, now, ms);
      else if (s == S_MUSIC) drawMusic(t, now, ms);
      else drawClock(w, now, s == S_NIGHT, ms / 1000.0f);
    }
    drawMs = max((uint32_t)drawMs, millis() - ms);
    lastDraw = ms;
    minuteDrawn = now / 60;
    lastScreen = s;
  }
  delay(5);
}
