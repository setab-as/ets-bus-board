// Shared types. They live in a header because Arduino puts its generated
// function declarations above the sketch's own code.
#pragma once
#include <Arduino.h>
#include <time.h>

// A vertical gradient: top colour, middle colour at `stop` (0..1), bottom colour.
struct Grad {
  uint32_t top, mid;
  float stop;
  uint32_t bottom;
};

struct Departure {
  time_t expected, scheduled;
  bool realtime, cancelled;
};

struct BusData {
  bool ok = false;
  String route = "", dest = "", stop = "";
  uint32_t routeColor = 0xF37727, routeText = 0x000000;
  Departure deps[6];
  int n = 0;
};

struct Weather {
  bool ok = false;
  int temp = 0, feels = 0, code = 0, high = 0, low = 0;
  bool isDay = true;
  String text;
};

enum Kind { K_NONE, K_CLEAR, K_PARTLY, K_CLOUDY, K_FOG, K_RAIN, K_SNOW, K_STORM };
enum Screen { S_BUS, S_MUSIC, S_CLOCK, S_NIGHT };

// What Spotify is playing, as the board shows it.
struct Track {
  bool ok = false;       // Spotify has answered at least once
  bool active = false;   // something is loaded (playing or paused)
  bool playing = false;
  bool hasArt = false;   // the album art for this track is in the art buffer
  String title, artist, album, uri, artUrl, next;
  uint32_t progress = 0, duration = 0;  // ms
  uint32_t at = 0;           // millis() when progress was read
  uint32_t lastPlaying = 0;  // millis() when it was last seen playing
  String error;              // set when Spotify needs reconnecting
};

// Smooth-edged letters in flash (smooth_fonts.h), 16 shades per pixel.
struct SmoothGlyph {
  uint16_t at;           // where its pixels start
  uint8_t w, h;
  int8_t left, top;      // from the pen position on the baseline
  uint16_t advance;      // 1/16 px
};
struct SmoothFont {
  const uint8_t *bits;
  const SmoothGlyph *glyphs;
  const char *chars;     // the characters it has, or nullptr for all of ASCII
  uint8_t count;
};

// Colours down a glossy surface: a to b in the top half, c to d in the bottom half.
struct Gloss {
  uint32_t a, b, c, d;
};
