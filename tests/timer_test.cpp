// Tests for firmware/bus_board/countdown.h and screens.h, run on a PC by test_firmware.py.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../firmware/bus_board/config.h"
#include "../firmware/bus_board/countdown.h"
#include "../firmware/bus_board/screens.h"

static int failures = 0;
static void check(bool ok, const char *what) {
  if (!ok) printf("FAILED: %s\n", what), failures++;
}
static Countdown typed(const char *keys, uint32_t ms = 0) {
  Countdown c;
  for (const char *k = keys; *k; k++) c.press(*k, ms);
  return c;
}

static void typing() {
  check(typed("1230").typed == 1230, "digits come in from the right");
  check(typed("1230").chosen() == 12 * 60 + 30, "four digits are minutes and seconds");
  check(typed("90").chosen() == 90, "90 is ninety seconds");
  check(typed("12309").typed == 1230, "a fifth digit is ignored");
  check(typed("9999").chosen() == 99 * 60 + 59, "the longest timer is 99:59");
  check(typed("005").typed == 5, "leading zeros don't use up digits");
  check(typed("123D").typed == 12, "Del takes the last digit off");
  check(typed("123C").typed == 0, "Clear starts over");
  check(typed("S").phase == Countdown::SETTING, "Start does nothing without a time");
}

static void countingDown() {
  Countdown c = typed("10S", 5000);
  check(c.phase == Countdown::RUNNING, "Start starts it");
  check(c.secondsLeft(5000) == 10, "it starts at the full time");
  check(c.secondsLeft(5001) == 10 && c.secondsLeft(6000) == 9, "a second is shown until it's used up");
  c.tick(14999);
  check(c.phase == Countdown::RUNNING, "it isn't done early");
  c.tick(15000);
  check(c.phase == Countdown::DONE, "it's done on time");
  check(c.secondsLeft(20000) == 0, "it stays at zero");

  c = typed("10S", 0xFFFFFFFF - 3000);  // millis() starts again from 0 after 49 days
  c.tick(2000);
  check(c.phase == Countdown::RUNNING && c.secondsLeft(2000) == 5, "it keeps counting when millis() wraps");
  c.tick(7000);
  check(c.phase == Countdown::DONE, "it finishes after millis() wraps");
}

static void pausing() {
  Countdown c = typed("10S", 0);
  c.press('S', 3000);
  check(c.phase == Countdown::PAUSED, "the big button pauses it");
  c.tick(600000);
  check(c.phase == Countdown::PAUSED && c.secondsLeft(600000) == 7, "a paused timer keeps its time");
  c.press('S', 600000);
  check(c.phase == Countdown::RUNNING && c.secondsLeft(600000) == 7, "the big button resumes it");
  c.press('R', 601000);
  check(c.phase == Countdown::SETTING && c.typed == 10, "Reset goes back to the time that was typed");
  c.press('5', 602000);
  check(c.typed == 5, "the next digit then starts a new time");

  c = typed("10S", 0);
  c.press('S', 10500);  // the tap came in just after it ran out
  check(c.phase == Countdown::DONE, "a pause that's too late doesn't bring it back");
}

static void timesUp() {
  Countdown c = typed("10S", 0);
  c.tick(10020);
  check(c.lit(10020) && !c.lit(10520) && c.lit(11020), "it flashes on and off every half second");
  uint32_t on = c.shows(10020);
  check(c.shows(10400) == on && c.shows(10520) != on, "the screen is redrawn for each flash");
  c.press('S', 12000);
  check(c.phase == Countdown::SETTING, "Stop ends it");
  check(typed("10S", 0).shows(500) != typed("10S", 0).shows(1500), "the screen is redrawn for each second");
  check(typed("10S", 0).shows(500) == typed("10S", 0).shows(900), "and not in between");
}

static void holdingTheScreen() {
  Countdown c;
  check(!c.on(), "a timer that's being set doesn't hold the screen");
  c = typed("10S", 0);
  check(c.on(), "a running timer holds the screen");
  c.press('S', 1000);
  check(c.on(), "a paused timer holds the screen");
  c.press('S', 1000);
  c.tick(20000);
  check(c.on(), "a finished timer holds the screen until it's stopped");
}

static void tapping() {
  Countdown c;
  const char *keys = "123456789C0D";
  bool all = true;
  for (int i = 0; i < 12; i++) {
    int x = PAD_X + i % 3 * (KEY_W + KEY_GAP), y = i / 3 * (KEY_H + KEY_GAP);
    all = all && c.hit(x, y) == keys[i] && c.hit(x + KEY_W - 1, y + KEY_H - 1) == keys[i];
  }
  check(all, "each key answers over its whole area");
  check(c.hit(319, 239) == 'D' && c.hit(PAD_X, 239) == 'C', "the corners of the keypad work");
  check(c.hit(70, 217) == 'S', "Start is under the time");
  check(c.hit(20, 90) == 'H' && c.hit(120, 90) == 'H', "a tap anywhere beside the keypad goes home");
  c = typed("10S", 0);
  check(c.hit(100, 217) == 'S' && c.hit(270, 217) == 'R', "a running timer has Pause and Reset");
  check(c.hit(20, 90) == 0 && c.hit(300, 90) == 0, "taps elsewhere don't leave a running timer");
  c.tick(10000);
  check(c.hit(20, 20) == 'S' && c.hit(300, 217) == 'S', "when time's up, a tap anywhere stops it");
}

static void tappingHome() {
  check(appAt(80, 73, true) == S_BUS && appAt(240, 73, true) == S_MUSIC, "the top icons are bus times and music");
  check(appAt(80, 175, true) == S_CLOCK && appAt(240, 175, true) == S_TIMER, "the bottom icons are the clock and the timer");
  check(appAt(0, 0, true) == S_BUS && appAt(319, 0, true) == S_MUSIC && appAt(0, 239, true) == S_CLOCK &&
        appAt(319, 239, true) == S_TIMER, "each icon answers over its whole quarter of the screen");
  check(appAt(80, 128, true) == S_BUS && appAt(80, 141, true) == S_CLOCK, "a label belongs to the icon above it");
  check(appAt(80, 73, false) == S_BUS && appAt(240, 73, false) == S_CLOCK && appAt(80, 175, false) == S_TIMER,
        "without Spotify the other icons move up");
  check(appAt(240, 175, false) == S_HOME, "and the empty place opens nothing");
}

static void leavingHome() {
  const uint32_t T = 5000;
  Navigator n;
  check(n.current(S_CLOCK, T) == S_CLOCK && n.current(S_BUS, T) == S_BUS, "the board picks until someone taps");
  n.open(S_HOME, S_CLOCK, T);
  check(n.current(S_CLOCK, T + 119999) == S_HOME, "the home screen stays for 2 minutes");
  check(n.current(S_CLOCK, T + 120000) == S_CLOCK, "then it gives way to the clock");
  check(n.current(S_MUSIC, T + 120001) == S_MUSIC, "and the board picks again");
  n.open(S_HOME, S_BUS, 0xFFFFFFFF - 3000);  // millis() starts again from 0 after 49 days
  check(n.current(S_BUS, 2000) == S_HOME, "home stays when millis() wraps");
  check(n.current(S_BUS, 120000) == S_BUS, "and still gives way after that");
}

static void comingUpOverHome() {
  const uint32_t T = 5000;
  Navigator n;
  n.open(S_HOME, S_CLOCK, T);
  check(n.current(S_CLOCK, T + 9000) == S_HOME, "home stays while nothing is due");
  check(n.current(S_MUSIC, T + 10000) == S_MUSIC, "music that starts comes up over home");
  check(n.current(S_CLOCK, T + 11000) == S_CLOCK, "and home doesn't come back when it stops");
  n.open(S_HOME, S_CLOCK, T);
  check(n.current(S_BUS, T + 10000) == S_BUS, "so do bus times when they're due");
  n.open(S_HOME, S_MUSIC, T);
  check(n.current(S_MUSIC, T + 14999) == S_HOME, "with music already on, there are 15 seconds to pick an app");
  check(n.current(S_MUSIC, T + 15000) == S_MUSIC, "then Now Playing comes back");
  n.open(S_HOME, S_MUSIC, T);
  n.open(S_BUS, S_MUSIC, T + 10000);
  check(n.current(S_MUSIC, T + 60000) == S_BUS, "but not over an app they picked");
  n.open(S_HOME, S_MUSIC, T);
  check(n.current(S_CLOCK, T + 20000) == S_HOME && n.current(S_CLOCK, T + 119999) == S_HOME, "without music, home stays for 2 minutes");
  n.open(S_HOME, S_MUSIC, T);
  check(n.current(S_CLOCK, T + 1000) == S_HOME, "home stays when music stops");
  check(n.current(S_MUSIC, T + 2000) == S_MUSIC, "and new music comes up");
  n.open(S_HOME, S_CLOCK, T);
  check(n.current(S_NIGHT, T + 1000) == S_HOME, "home stays when the night starts");
}

static void keepingAppsOpen() {
  const uint32_t T = 5000, HOUR = 3600000;
  for (Screen app : {S_BUS, S_MUSIC, S_TIMER}) {
    Navigator n;
    n.open(app, S_CLOCK, T);
    check(n.current(S_CLOCK, T + HOUR) == app, "an app stays open");
    check(n.current(S_MUSIC, T + 2 * HOUR) == app && n.current(S_BUS, T + 3 * HOUR) == app &&
          n.current(S_NIGHT, T + 4 * HOUR) == app, "nothing comes up over it");
    n.open(S_HOME, S_NIGHT, T + 5 * HOUR);
    check(n.current(S_NIGHT, T + 5 * HOUR) == S_HOME, "until someone goes home");
  }
}

// The clock is where the board rests, so opening it mustn't stop bus times or music from coming up.
static void openingTheClock() {
  const uint32_t T = 5000, HOUR = 3600000;
  Navigator n;
  n.open(S_CLOCK, S_MUSIC, T);
  check(n.current(S_MUSIC, T + HOUR) == S_CLOCK, "the clock stays open over music that was already on");
  check(n.current(S_CLOCK, T + HOUR) == S_CLOCK && n.current(S_MUSIC, T + HOUR) == S_MUSIC, "but music that starts later comes up");
  n.open(S_CLOCK, S_CLOCK, T);
  check(n.current(S_BUS, T + HOUR) == S_BUS, "so do bus times in the morning");
  n.open(S_CLOCK, S_CLOCK, T);
  check(n.current(S_NIGHT, T + HOUR) == S_NIGHT, "and it dims at night");
  n.open(S_CLOCK, S_NIGHT, T);
  check(n.current(S_NIGHT, T + 119999) == S_CLOCK, "opened at night, it's bright with the weather");
  check(n.current(S_NIGHT, T + 120000) == S_NIGHT, "and dims after 2 minutes");
}

static void touching() {
  check(toPixel(200, 200, 3900, 320) == 0 && toPixel(3900, 200, 3900, 320) == 319, "the edges map to the edges");
  check(toPixel(2050, 200, 3900, 320) == 160, "the middle maps to the middle");
  check(toPixel(100, 200, 3900, 320) == 0 && toPixel(4095, 200, 3900, 320) == 319, "readings past the edge stay on the screen");

  TapDetector d;
  check(d.update(true, 1000), "a touch is a tap");
  check(!d.update(true, 1100) && !d.update(true, 5000), "holding is still one tap");
  check(!d.update(false, 5005) && !d.update(true, 5010), "a flicker while holding isn't another tap");
  d.update(false, 5100);
  check(d.update(true, 5200), "lifting the finger allows the next tap");
}

// Raw readings from the board for presses on known keys, 27 December 2026.
static void realTaps() {
  static const struct { char key; int x, y; } TAPS[] = {
      {'1', 2346, 638}, {'3', 3703, 634}, {'D', 3700, 3301}, {'C', 2449, 3287}, {'5', 3267, 1499}, {'C', 2351, 3285},
      {'5', 3183, 1456}, {'1', 2438, 624}, {'3', 3698, 640}, {'D', 3814, 3302}, {'C', 2507, 3220}, {'5', 3071, 1575}};
  Countdown c;
  bool all = true;
  for (auto &t : TAPS)
    all = all && c.hit(toPixel(t.x, TOUCH_X_MIN, TOUCH_X_MAX, 320), toPixel(t.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 240)) == t.key;
  check(all, "real presses land on the key that was pressed");
}

int main() {
  typing();
  countingDown();
  pausing();
  timesUp();
  holdingTheScreen();
  tapping();
  tappingHome();
  leavingHome();
  comingUpOverHome();
  keepingAppsOpen();
  openingTheClock();
  touching();
  realTaps();
  if (!failures) printf("ok\n");
  return failures;
}
