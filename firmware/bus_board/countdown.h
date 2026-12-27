// The timer behind the timer screen (timer_screen.ino): typing a time, counting down and
// what each tap hits. No Arduino calls, so tests/timer_test.cpp can check it on a PC.
// Times called `ms` are millis().
#pragma once
#include <stdint.h>

// The keypad fills the right of the screen: 3 keys across, 4 down.
const int PAD_X = 144, KEY_W = 56, KEY_H = 57, KEY_GAP = 4;
const int TIMER_BAR_Y = 193;    // top of the buttons along the bottom
const int TIMER_RESET_X = 214;  // left edge of Reset

struct Countdown {
  enum Phase : uint8_t { SETTING, RUNNING, PAUSED, DONE };
  Phase phase = SETTING;
  uint16_t typed = 0;   // the digits typed, minutes then seconds: 1230 is 12:30
  bool fresh = true;    // the next digit starts a new time
  uint32_t endsAt = 0;  // while running, and since when it's done
  uint32_t leftMs = 0;  // while paused

  bool on() const { return phase != SETTING; }  // on: the timer keeps the screen
  uint32_t chosen() const {  // seconds
    uint32_t s = typed / 100 * 60 + typed % 100;
    return s < 5999 ? s : 5999;
  }
  uint32_t secondsLeft(uint32_t ms) const {
    int32_t left = phase == RUNNING ? (int32_t)(endsAt - ms) : phase == PAUSED ? (int32_t)leftMs : 0;
    return left > 0 ? (left + 999) / 1000 : 0;
  }
  bool lit(uint32_t ms) const { return phase == DONE && (ms - endsAt) / 500 % 2 == 0; }  // the flash when time's up
  // A number that changes whenever a timer that's on has to be drawn again.
  uint32_t shows(uint32_t ms) const { return phase == DONE ? 10000 + lit(ms) : secondsLeft(ms); }

  void tick(uint32_t ms) {
    if (phase == RUNNING && (int32_t)(endsAt - ms) <= 0) phase = DONE;
  }

  // Keys: 0-9, C(lear), D(elete), R(eset), and S for the big button, which is
  // Start, Pause, Resume or Stop.
  void press(char key, uint32_t ms) {
    if (phase == RUNNING) {
      tick(ms);
      if (phase == DONE) return;  // it ran out just before the tap: don't take that for Stop
    }
    if (phase == SETTING) {
      if (key >= '0' && key <= '9') {
        if (fresh) typed = 0;
        if (typed < 1000) typed = typed * 10 + (key - '0');
      }
      if (key == 'C') typed = 0;
      if (key == 'D') typed /= 10;
      fresh = false;
      if (key == 'S' && typed) endsAt = ms + chosen() * 1000, phase = RUNNING;
    } else if (key == 'R' || (key == 'S' && phase == DONE)) {
      phase = SETTING;
      fresh = true;
    } else if (key == 'S' && phase == RUNNING) {
      leftMs = endsAt - ms;
      phase = PAUSED;
    } else if (key == 'S') {
      endsAt = ms + leftMs;
      phase = RUNNING;
    }
  }

  // The key at a point on the screen; '<' or '>' to change screens, or 0 for nothing.
  char hit(int x, int y) const {
    if (phase == DONE) return 'S';  // a tap anywhere stops it
    const bool bar = y >= TIMER_BAR_Y - 5;
    if (on()) return !bar ? 0 : x < TIMER_RESET_X - 2 ? 'S' : 'R';
    if (x >= PAD_X - 2) {  // the gaps count as the key before them
      int col = (x - PAD_X) / (KEY_W + KEY_GAP), row = y / (KEY_H + KEY_GAP);
      return "123456789C0D"[row * 3 + col];
    }
    return bar ? 'S' : x < PAD_X / 2 ? '<' : '>';
  }
};
