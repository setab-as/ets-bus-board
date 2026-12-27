// Back LED glow: the RGB LED on the back of the board lights up the wall behind it.
//   - Bus screen: amber when it's nearly time to leave, breathing red when it's time to go
//   - Now Playing: the main colour of the album cover (dimmer when paused)
//   - Timer: flashing red with the screen when time's up
//   - Everything else: off

const int LED_R = 22, LED_G = 16, LED_B = 17;  // E32R28T: red is on IO22 (not 4 like most CYDs); on when low

static volatile uint32_t artGlow = 0;  // main colour of the current cover, 0xRRGGBB

// Strength of red, green and blue in percent ("white r g b" in the network log changes it until a restart).
static int balance[3] = {GLOW_BALANCE_R, GLOW_BALANCE_G, GLOW_BALANCE_B};

static void glowWrite(float r, float g, float b) {
  float d[3] = {r, g, b}, before = 0, after = 0;
  for (int i = 0; i < 3; i++) {
    d[i] = powf(constrain(d[i], 0.0f, 255.0f) / 255, 2.2f);
    before = max(before, d[i]);
    d[i] *= balance[i] / 100.0f;
    after = max(after, d[i]);
  }
  // The balance only shifts the mix: scale back up so plain red stays as bright as before.
  float k = after > 0 ? before / after : 0;
  auto out = [&](float v) { return 255 - (int)(255 * min(v * k, 1.0f) + 0.5f); };
  ledcWrite(LED_R, out(d[0]));
  ledcWrite(LED_G, out(d[1]));
  ledcWrite(LED_B, out(d[2]));
}

void glowBegin() {
  ledcAttach(LED_R, 5000, 8);
  ledcAttach(LED_G, 5000, 8);
  ledcAttach(LED_B, 5000, 8);
  glowWrite(0, 0, 0);
}

// Minutes until I need to leave for the next bus I can still catch, or 9999 if none soon.
int busLeaveIn(const BusData &b, time_t now) {
  if (!b.ok || !clockSet()) return 9999;
  for (int i = 0; i < b.n; i++) {
    if (b.deps[i].cancelled) continue;
    float mins = (b.deps[i].expected - now) / 60.0;
    if (mins - WALK_MIN < -0.25) continue;
    return mins > SOON_WINDOW_MIN ? 9999 : (int)floor(mins - WALK_MIN);
  }
  return 9999;
}

static uint32_t ledTestUntil = 0;  // "led" in the network log lights each pin alone for 3 s
void ledTest() {
  ledTestUntil = millis() + 36000;
  logf("LED test: pin %d, then %d, then %d, 3 s each, repeating for 36 s\n", LED_R, LED_G, LED_B);
}

// "white" in the network log lights the glow's white for 2 minutes; "white 100 90 80"
// also tries a new colour balance.
static uint32_t whiteTestUntil = 0;
void whiteTest(const String &cmd) {
  int r, g, b;
  if (sscanf(cmd.c_str(), "white %d %d %d", &r, &g, &b) == 3) {
    balance[0] = constrain(r, 0, 100);
    balance[1] = constrain(g, 0, 100);
    balance[2] = constrain(b, 0, 100);
  }
  ledTestUntil = 0;
  whiteTestUntil = millis() + 120000;
  logf("white test for 2 min, balance %d %d %d\n", balance[0], balance[1], balance[2]);
}

void glowTick(Screen s, const BusData &b, const Track &t, time_t now) {
  if (ledTestUntil && (int32_t)(ledTestUntil - millis()) > 0) {
    int step = ((36000 - (ledTestUntil - millis())) / 3000) % 3;
    ledcWrite(LED_R, step == 0 ? 0 : 255);
    ledcWrite(LED_G, step == 1 ? 0 : 255);
    ledcWrite(LED_B, step == 2 ? 0 : 255);
    return;
  }
  ledTestUntil = 0;
  static float cr = 0, cg = 0, cb = 0;
  static uint32_t last = 0;
  uint32_t ms = millis();
  if (ms - last < 20) return;
  float dt = (ms - last) / 1000.0f;
  last = ms;

  if (GLOW_ON && countdown.phase == Countdown::DONE) {  // straight on and off, not eased
    cr = countdown.lit(ms) ? GLOW_MAX : 0;
    cg = cb = 0;
    return glowWrite(cr, cg, cb);
  }
  if (whiteTestUntil && (int32_t)(whiteTestUntil - ms) <= 0) whiteTestUntil = 0;
  uint32_t colour = 0;
  float level = 0;
  if (whiteTestUntil) {
    colour = GLOW_WHITE;
    level = 1;
  } else if (GLOW_ON && s == S_BUS) {
    int leaveIn = busLeaveIn(b, now);
    if (leaveIn <= 1) colour = 0xFF1800, level = 0.6f + 0.4f * sinf(ms / 1000.0f * 2 * PI / 2.0f);  // breathe every 2 s
    else if (leaveIn <= 5) colour = 0xFF7A00, level = 1;
  } else if (GLOW_ON && s == S_MUSIC && t.active) {
    colour = artGlow;
    level = t.playing ? 1 : 0.3f;
  }
  float k = 1 - expf(-dt * 2.5f);  // ease toward the new colour over about a second
  float scale = level * GLOW_MAX / 255.0f;
  cr += (((colour >> 16) & 255) * scale - cr) * k;
  cg += (((colour >> 8) & 255) * scale - cg) * k;
  cb += ((colour & 255) * scale - cb) * k;
  glowWrite(cr, cg, cb);
}
