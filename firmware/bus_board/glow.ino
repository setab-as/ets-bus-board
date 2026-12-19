// Back LED glow: the RGB LED on the back of the board lights up the wall behind it.
//   - Bus screen: amber when it's nearly time to leave, breathing red when it's time to go
//   - Now Playing: the main colour of the album cover (dimmer when paused)
//   - Everything else: off

const int LED_R = 4, LED_G = 16, LED_B = 17;  // the LED is on when its pin is low

static volatile uint32_t artGlow = 0;  // main colour of the current cover, 0xRRGGBB

static void glowWrite(float r, float g, float b) {
  auto out = [](float v) { return 255 - (int)(255 * powf(constrain(v, 0.0f, 255.0f) / 255, 2.2f) + 0.5f); };
  ledcWrite(LED_R, out(r));
  ledcWrite(LED_G, out(g));
  ledcWrite(LED_B, out(b));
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

void glowTick(Screen s, const BusData &b, const Track &t, time_t now) {
  static float cr = 0, cg = 0, cb = 0;
  static uint32_t last = 0;
  uint32_t ms = millis();
  if (ms - last < 20) return;
  float dt = (ms - last) / 1000.0f;
  last = ms;

  uint32_t colour = 0;
  float level = 0;
  if (GLOW_ON && s == S_BUS) {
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
