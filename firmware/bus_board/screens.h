// Which screens there are, and how taps move between them. No Arduino calls, so
// tests/timer_test.cpp can check it on a PC.
#pragma once
#include <stdint.h>

enum Screen { S_BUS, S_MUSIC, S_CLOCK, S_NIGHT, S_TIMER };

// The screen after (or before) this one: bus times, Now Playing, clock, timer and round again.
inline Screen neighbour(Screen from, bool forward, bool hasMusic) {
  static const Screen RING[] = {S_BUS, S_MUSIC, S_CLOCK, S_TIMER};
  int i = 2;  // the night clock counts as the clock
  for (int k = 0; k < 4; k++)
    if (RING[k] == from) i = k;
  do i = (i + (forward ? 1 : 3)) % 4;
  while (RING[i] == S_MUSIC && !hasMusic);
  return RING[i];
}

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
