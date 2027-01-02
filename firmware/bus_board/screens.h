// Which screens there are, what a tap opens, and what's showing when nobody taps. No Arduino
// calls, so tests/timer_test.cpp can check it on a PC. Times called `ms` are millis().
#pragma once
#include <stdint.h>
#include "config.h"

enum Screen { S_BUS, S_MUSIC, S_CLOCK, S_NIGHT, S_TIMER, S_HOME };

// The home screen has two rows of two icons, and each answers over its quarter of the screen.
const int APP_W = 160, APP_ROW2_Y = 135;

// The app in a place on the home screen: 0 and 1 on top, 2 and 3 below. S_HOME if it's empty.
inline Screen appIn(int place, bool hasMusic) {
  static const Screen APPS[] = {S_BUS, S_MUSIC, S_CLOCK, S_TIMER};
  if (!hasMusic && place > 0) place++;  // the others move up
  return place < 4 ? APPS[place] : S_HOME;
}
inline Screen appAt(int x, int y, bool hasMusic) {
  return appIn((y >= APP_ROW2_Y ? 2 : 0) + (x >= APP_W ? 1 : 0), hasMusic);
}

// What's showing: the screen someone opened, or else the board's own pick for now (`byTime`).
struct Navigator {
  bool opened = false;
  Screen screen = S_HOME;     // what they opened,
  uint32_t at = 0;            // when,
  Screen instead = S_CLOCK;   // and what the board would have shown (on home, the latest pick)

  void open(Screen s, Screen byTime, uint32_t ms) {
    opened = true;
    screen = s;
    at = ms;
    instead = byTime;
  }
  Screen current(Screen byTime, uint32_t ms) {
    const bool recent = ms - at < (screen == S_HOME && byTime == S_MUSIC ? HOME_MUSIC_MS : HOME_MS);
    // Bus times and music that come due come up over the home screen, but not over an app.
    if (screen == S_HOME) {
      const bool due = byTime != instead && (byTime == S_BUS || byTime == S_MUSIC);
      opened = opened && recent && !due;
      instead = byTime;
    }
    // The clock is where the board rests, so it only stays until the board's own pick changes.
    // In the night hours that pick is the dimmed clock, which comes back after HOME_MS.
    if (screen == S_CLOCK) opened = opened && byTime == instead && (byTime != S_NIGHT || recent);
    return opened ? screen : byTime;
  }
};

// A raw touch reading as a pixel, 0 to size - 1. `lo` and `hi` are the readings at the edges.
inline int toPixel(int raw, int lo, int hi, int size) {
  int at = (raw - lo) * size / (hi - lo);
  return at < 0 ? 0 : at >= size ? size - 1 : at;
}

// Turns "is it touched" into single taps. Touch readings can drop out for a moment under a
// light finger, so a new tap only counts once the finger has been up for a while.
struct TapDetector {
  bool wasDown = false;
  uint32_t liftedAt = 0;
  bool update(bool down, uint32_t ms) {
    if (wasDown && !down) liftedAt = ms;
    bool tap = down && !wasDown && ms - liftedAt > 60;
    wasDown = down;
    return tap;
  }
};
