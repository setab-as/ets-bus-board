// The home screen: an icon for each app, with its name below. What a tap opens, and when this
// screen gives way to the clock, is in screens.h. It's drawn in the plain look's style whatever
// LOOK is, and uses no memory of its own. Arduino joins the .ino files in alphabetical order
// and this one uses plain_look.ino, so its name has to come after that.

// Icons on a 68 px square whose top left corner is (x0, y0).
static const int ICON_SIZE = 68;
static const uint32_t BUS_BLUE = 0x0A6CC0, MUSIC_PINK = 0xC2255C, CLOCK_GREY = 0x55606D, CLOCK_HANDS = 0x14181E;

static void busIcon(int x0, int y0) {
  fill(x0, y0, ICON_SIZE, ICON_SIZE, BUS_BLUE);
  box(x0 + 18, y0 + 50, 8, 8, 2, WHITE);  // wheels
  box(x0 + 42, y0 + 50, 8, 8, 2, WHITE);
  box(x0 + 15, y0 + 12, 38, 40, 5, WHITE);
  box(x0 + 23, y0 + 16, 22, 4, 1, BUS_BLUE);  // the sign, the windshield and the lights
  box(x0 + 19, y0 + 24, 30, 15, 2, BUS_BLUE);
  dot(x0 + 22.5f, y0 + 45.5f, 2.5f, BUS_BLUE);
  dot(x0 + 45.5f, y0 + 45.5f, 2.5f, BUS_BLUE);
}
static void musicIcon(int x0, int y0) {
  fill(x0, y0, ICON_SIZE, ICON_SIZE, MUSIC_PINK);
  dot(x0 + 22, y0 + 49, 7.5f, WHITE);
  dot(x0 + 46, y0 + 44, 7.5f, WHITE);
  stroke(x0 + 27.5f, y0 + 24, x0 + 27.5f, y0 + 48, 2, WHITE);
  stroke(x0 + 51.5f, y0 + 19, x0 + 51.5f, y0 + 43, 2, WHITE);
  // The bar joining the two stems: upright ends, 8 px thick, rising 6 px over its 28.
  shape(x0 + 25.5f, y0 + 13, x0 + 53.5f, y0 + 27, [=](float x, float y) {
    float along = x - x0 - 25.5f, middle = y0 + 23 - along * 6 / 28;
    return max(max(-along, along - 28), fabsf(y - middle) - 4);
  }, WHITE);
}
static void clockIcon(int x0, int y0) {
  fill(x0, y0, ICON_SIZE, ICON_SIZE, CLOCK_GREY);
  dot(x0 + 34, y0 + 34, 22, WHITE);
  stroke(x0 + 34, y0 + 34, x0 + 25, y0 + 28, 2.5f, CLOCK_HANDS);
  stroke(x0 + 34, y0 + 34, x0 + 47, y0 + 24.5f, 1.5f, CLOCK_HANDS);
  dot(x0 + 34, y0 + 34, 3, CLOCK_HANDS);
}
static void timerIcon(int x0, int y0) {
  const float cx = x0 + 34, cy = y0 + 38;
  fill(x0, y0, ICON_SIZE, ICON_SIZE, WARN);
  box(x0 + 28, y0 + 8, 12, 5, 1, 0x000000);  // the buttons
  stroke(cx, y0 + 12, cx, y0 + 19, 2.5f, 0x000000);
  stroke(x0 + 49, y0 + 19, x0 + 53, y0 + 23, 2.5f, 0x000000);
  shape(cx - 21.5f, cy - 21.5f, cx + 21.5f, cy + 21.5f,
        [=](float x, float y) { return fabsf(hypotf(x - cx, y - cy) - 19) - 2.5f; }, 0x000000);
  stroke(cx, cy, cx, y0 + 27, 2.5f, 0x000000);
}

void drawHome(time_t now) {
  char date[16] = "";
  if (clockSet()) {
    struct tm lt;
    localtime_r(&now, &lt);
    strftime(date, sizeof date, "%a, %b %e", &lt);
  }
  String dateS = date;
  dateS.replace("  ", " ");

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginPlain(y0);
    plainText(dateS, EDGE, 24, WHITE, B20);
    if (clockSet()) plainText(hourMin(now), W - EDGE, 24, WHITE, B20, RIGHT_AT);
    for (int place = 0; place < 4; place++) {
      const int middle = place % 2 * APP_W + APP_W / 2, x = middle - ICON_SIZE / 2, y = place < 2 ? 39 : 141;
      const char *name = nullptr;
      switch (appIn(place, spotifyEnabled())) {
        case S_BUS: busIcon(x, y), name = "Bus"; break;
        case S_MUSIC: musicIcon(x, y), name = "Music"; break;
        case S_CLOCK: clockIcon(x, y), name = "Clock"; break;
        case S_TIMER: timerIcon(x, y), name = "Timer"; break;
        default: break;
      }
      if (name) plainText(name, middle, y + 89, WHITE, B20, MIDDLE_AT);
    }
    endBand();
  }
}
