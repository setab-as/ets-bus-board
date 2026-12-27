// The timer screen: a keypad to type a time, then a large countdown that keeps the screen
// until it's stopped. When time's up, the screen flashes yellow and the back LED red (glow.ino).
//
// The rules and the places of the buttons are in countdown.h. It's drawn in the plain look's
// style whatever LOOK is, and like that look it uses no memory of its own.

static void timerButton(const char *label, int x, int y, int w, int h, uint32_t bg, const GFXfont *f, uint32_t ink = WHITE) {
  fill(x, y, w, h, bg);
  boldText(label, x + w / 2, y + h / 2 + (f == F35 ? 13 : 8), ink, f, C_BASELINE);
}

static void drawTimerKeypad(const String &clockS) {
  static const char *const LABELS[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "Clear", "0", "Del"};
  const bool any = countdown.typed > 0;
  char typed[8];
  snprintf(typed, sizeof typed, "%d:%02d", countdown.typed / 100, countdown.typed % 100);

  plainText("Timer", EDGE, 24, WHITE, B20);
  plainText(clockS, 130, 24, WHITE, B20, RIGHT_AT);
  plainText(typed, 128, 118, any ? WHITE : MUTED, B44, RIGHT_AT);
  plainText("min", 43, 141, SOFT, R17, MIDDLE_AT);
  plainText("sec", 104, 141, SOFT, R17, MIDDLE_AT);
  timerButton("Start", 0, TIMER_BAR_Y, PAD_X - KEY_GAP, H - TIMER_BAR_Y, any ? 0x0F7A43 : IDLE, F35, any ? WHITE : 0xA9B1BB);
  for (int i = 0; i < 12; i++) {
    int x = PAD_X + i % 3 * (KEY_W + KEY_GAP), y = i / 3 * (KEY_H + KEY_GAP);
    if (strlen(LABELS[i]) == 1) {
      timerButton(LABELS[i], x, y, KEY_W, KEY_H, IDLE, F35);
    } else {
      fill(x, y, KEY_W, KEY_H, IDLE);
      plainText(LABELS[i], x + KEY_W / 2, y + KEY_H / 2 + 6, WHITE, B17, MIDDLE_AT);
    }
  }
}

void drawTimer(time_t now, uint32_t ms) {
  const Countdown &c = countdown;
  const bool done = c.phase == Countdown::DONE, paused = c.phase == Countdown::PAUSED, lit = c.lit(ms);
  const uint32_t left = c.secondsLeft(ms), ink = lit ? 0x000000 : WHITE;
  const String clockS = clockSet() ? hourMin(now) : "";
  char big[8];
  snprintf(big, sizeof big, "%u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    if (!c.on()) {
      drawTimerKeypad(clockS);
    } else if (done) {
      if (lit) fill(0, 0, W, TIMER_BAR_Y, WARN);
      boldText("Time's up", EDGE, 48, ink, F35);
      bigDigits(big, 7, 148, ink);
      timerButton("Stop", 0, TIMER_BAR_Y, W, H - TIMER_BAR_Y, 0xD3222A, F35);
    } else {
      plainText(paused ? "Paused" : "Timer", EDGE, 24, paused ? WARN : WHITE, B20);
      plainText(clockS, W - EDGE, 24, WHITE, B20, RIGHT_AT);
      bigDigits(big, 7, 148, WHITE);
      timerButton(paused ? "Resume" : "Pause", 0, TIMER_BAR_Y, TIMER_RESET_X - KEY_GAP, H - TIMER_BAR_Y, paused ? 0x0F7A43 : IDLE, F35);
      timerButton("Reset", TIMER_RESET_X, TIMER_BAR_Y, W - TIMER_RESET_X, H - TIMER_BAR_Y, IDLE, F24);
    }
    endBand();
  }
}
