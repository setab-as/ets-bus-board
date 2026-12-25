// Now Playing: what's on Spotify, with the album art and its reflection.
//
// The board has its own Spotify sign-in (firmware/spotify_login.py puts it in
// secrets.h). When the board refreshes its access, Spotify may hand back a new
// refresh token; the newest one is kept in flash so it survives restarts.

const int ART = 140;           // album art size on screen
const int ART_X = 8, ART_Y = 26;
const int REFL = 31;           // reflection height (the mock shows ~22% of the art)
const int INFO_X = ART_X + ART + 10;

static uint16_t *artBuf = nullptr;  // ART x ART, RGB565

// The cover's main colour for the back LED: the most common vivid hue, at full brightness.
// Black-and-white covers, and mostly white ones with only a little colour, glow white.
static uint32_t coverColour() {
  float wsum[12] = {0}, rs[12] = {0}, gs[12] = {0}, bs[12] = {0}, total = 0, pale = 0;
  for (int i = 0; i < ART * ART; i += 7) {
    uint16_t v = artBuf[i];
    float r = ((v >> 11) & 31) / 31.0f, g = ((v >> 5) & 63) / 63.0f, b = (v & 31) / 31.0f;
    float mx = max(r, max(g, b)), mn = min(r, min(g, b)), c = mx - mn;
    total += 1;
    if (c < 0.12f && mx > 0.6f) pale += 1;  // white or light grey
    if (c < 0.12f || mx < 0.15f) continue;  // greys and near-black don't count
    float h = mx == r ? fmodf((g - b) / c + 6, 6) : mx == g ? (b - r) / c + 2 : (r - g) / c + 4;
    int bin = (int)(h * 2) % 12;
    float w = c * mx;  // vivid, bright pixels count most
    wsum[bin] += w, rs[bin] += r * w, gs[bin] += g * w, bs[bin] += b * w;
  }
  int best = 0;
  for (int k = 1; k < 12; k++) if (wsum[k] > wsum[best]) best = k;
  bool mostlyWhite = pale > total * 0.5f;
  if (wsum[best] < total * (mostlyWhite ? 0.08f : 0.02f)) return GLOW_WHITE;
  float r = rs[best] / wsum[best], g = gs[best] / wsum[best], b = bs[best] / wsum[best];
  float mx = max(r, max(g, b)), mn = min(r, min(g, b)) / mx * 0.7f;
  auto ch = [&](float v) { return (uint32_t)constrain((v / mx - mn) / (1 - mn) * 255, 0.0f, 255.0f); };
  return ch(r) << 16 | ch(g) << 8 | ch(b);
}
static int artOffX = 0, artOffY = 0;  // crop of the decoded image
static String artLoadedUrl;
static volatile bool artDecoding = false;  // the art buffer is being rewritten

static Track trackShared;  // written by the fetch task under dataLock
static Preferences spotifyPrefs;
static String accessToken, refreshToken;
static uint32_t accessUntil = 0, spotifyWaitUntil = 0;

// The connection to Spotify's API is kept open between checks: opening a new one takes
// longer than the check itself.
static WiFiClientSecure apiClient;
static HTTPClient apiHttp;
static bool apiOpen = false;
static uint32_t apiRequests = 0, apiOpened = 0, apiMs = 0;  // for the log

// Closes it. This has to come before any other download, because two secure connections
// don't fit in memory at once.
void spotifyClose() {
  if (apiOpen) apiClient.stop();
  apiOpen = false;
  freeBlock = ESP.getMaxAllocHeap();
}

void logSpotifyStats() {
  if (!apiRequests) return;
  logf("diag: Spotify %u requests on %u new connections, %u ms each\n", (unsigned)apiRequests, (unsigned)apiOpened,
       (unsigned)(apiMs / apiRequests));
  apiRequests = apiOpened = apiMs = 0;
}

// Checksum of the stored album art, to spot anything changing it outside a decode.
uint32_t artChecksum() {
  uint32_t h = 2166136261u;
  for (int i = 0; artBuf && i < ART * ART; i++) h = (h ^ artBuf[i]) * 16777619u;
  return h;
}

// Sends the stored cover to the network log as hex rows (asked for with "art"),
// to compare it with Spotify's original on a PC.
void dumpArt() {
  if (!artBuf || artDecoding) return;
  String url = artLoadedUrl;
  static const char HEXD[] = "0123456789abcdef";
  char row[ART * 4 + 1];  // on the stack: a static buffer shifts memory layout
  xSemaphoreTake(logLock, portMAX_DELAY);
  logClient.printf("ARTDUMP %s %08x\n", url.c_str(), (unsigned)artChecksum());
  for (int r = 0; r < ART; r++) {
    for (int i = 0; i < ART; i++) {
      uint16_t v = artBuf[r * ART + i];
      for (int k = 0; k < 4; k++) row[i * 4 + k] = HEXD[(v >> (12 - 4 * k)) & 15];
    }
    row[ART * 4] = '\n';
    logClient.write((const uint8_t *)row, sizeof row);
  }
  logClient.print("ARTEND\n");
  xSemaphoreGive(logLock);
}

bool spotifyEnabled() { return SPOTIFY_REFRESH_TOKEN[0] != 0 && SPOTIFY_CLIENT_ID[0] != 0; }

static bool artBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *data) {
  for (int j = 0; j < h; j++) {
    int ty = y + j - artOffY;
    if (ty < 0 || ty >= ART) continue;
    for (int i = 0; i < w; i++) {
      int tx = x + i - artOffX;
      if (tx >= 0 && tx < ART) artBuf[ty * ART + tx] = data[j * w + i];
    }
  }
  return true;
}

void spotifyBegin() {
  artBuf = (uint16_t *)malloc(ART * ART * 2);
  if (!spotifyEnabled()) return;
  spotifyPrefs.begin("spotify", false);
  // A new sign-in in secrets.h replaces whatever the board had saved.
  if (spotifyPrefs.getString("seed", "") != SPOTIFY_REFRESH_TOKEN) {
    spotifyPrefs.putString("seed", SPOTIFY_REFRESH_TOKEN);
    spotifyPrefs.putString("rt", SPOTIFY_REFRESH_TOKEN);
  }
  refreshToken = spotifyPrefs.getString("rt", SPOTIFY_REFRESH_TOKEN);
}

void copyTrack(Track &out) { out = trackShared; }  // call with dataLock held

static void publishTrack(const Track &t) {
  xSemaphoreTake(dataLock, portMAX_DELAY);
  trackShared = t;
  dataChanged = true;
  xSemaphoreGive(dataLock);
}

static void needsReconnect() {
  Track t;
  t.ok = true;
  t.error = "Reconnect Spotify";
  publishTrack(t);
  spotifyWaitUntil = millis() + 10 * 60000;  // try again in 10 minutes
}

static bool refreshAccess() {
  spotifyClose();
  WiFiClientSecure client;
  client.setCACert(SPOTIFY_CAS);
  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(client, "https://accounts.spotify.com/api/token")) return false;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST("grant_type=refresh_token&refresh_token=" + refreshToken + "&client_id=" SPOTIFY_CLIENT_ID);
  String body = http.getString();
  http.end();
  if (code != 200) {
    char tlsErr[80] = "";
    client.lastError(tlsErr, sizeof tlsErr);
    logf("Spotify sign-in refresh -> %d (%s) heap %u, largest block %u\n", code, tlsErr, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    if (code == 400 || code == 401) needsReconnect();
    return false;
  }
  JsonDocument d;
  if (deserializeJson(d, body)) return false;
  accessToken = (const char *)(d["access_token"] | "");
  accessUntil = millis() + ((d["expires_in"] | 3600) - 60) * 1000UL;
  const char *rt = d["refresh_token"];
  if (rt && refreshToken != rt) {
    refreshToken = rt;
    spotifyPrefs.putString("rt", refreshToken);
  }
  return accessToken.length() > 0;
}

// GET an api.spotify.com path, keeping only the parts of the reply in `filter`.
static int spotifyGet(const String &path, JsonDocument &doc, JsonDocument &filter) {
  if (accessToken == "" || (int32_t)(millis() - accessUntil) >= 0)
    if (!refreshAccess()) return -1;
  bool refreshed = false;
  for (int attempt = 0; attempt < 3; attempt++) {
    uint32_t t0 = millis();
    bool reused = apiOpen && apiClient.connected();
    apiClient.setCACert(SPOTIFY_CAS);
    apiHttp.setTimeout(10000);
    if (!apiHttp.begin(apiClient, "https://api.spotify.com/v1" + path)) return -1;
    apiHttp.addHeader("Authorization", "Bearer " + accessToken);
    const char *keep[] = {"Retry-After", "Transfer-Encoding"};
    apiHttp.collectHeaders(keep, 2);
    apiOpen = true;
    int code = apiHttp.GET();
    apiRequests++;
    if (!reused) apiOpened++;
    if (code == 200) {
      BodyReader<WiFiClient> reader(*apiHttp.getStreamPtr(), apiHttp.getSize(),
                                    apiHttp.header("Transfer-Encoding").equalsIgnoreCase("chunked"));
      DeserializationError err = deserializeJson(doc, reader, DeserializationOption::Filter(filter));
      bool whole = !err && reader.finish();
      apiHttp.end();
      if (!whole) spotifyClose();  // the rest of this reply would end up in the next one
      apiMs += millis() - t0;
      if (err) logf("Spotify %s: reply unreadable (%s)\n", path.substring(0, 24).c_str(), err.c_str());
      return err ? -2 : 200;
    }
    if (code == 429) spotifyWaitUntil = millis() + max(5L, apiHttp.header("Retry-After").toInt()) * 1000UL;
    apiHttp.end();
    if (code != 204) spotifyClose();
    apiMs += millis() - t0;
    if (code < 0 && reused) continue;  // Spotify had closed the old connection: use a new one
    if (code == 401 && !refreshed && refreshAccess()) {
      refreshed = true;
      continue;
    }
    if (code != 204) logf("Spotify %s -> %d\n", path.substring(0, 24).c_str(), code);
    return code;
  }
  return -1;
}

static String joinNames(JsonArrayConst names) {
  String s;
  int n = 0;
  for (JsonObjectConst a : names) {
    if (n++ == 3) break;
    if (s.length()) s += ", ";
    s += (const char *)(a["name"] | "");
  }
  return s;
}

// The JPEG is decoded as it downloads, a few hundred bytes at a time, so the
// board never has to hold the whole file (it can't spare 40 KB next to HTTPS).
struct ArtStream {
  WiFiClient *s;
  int left;  // bytes still to come, or -1 if the server didn't say
  int used;  // bytes read so far
};

static size_t artInput(JDEC *jd, uint8_t *buf, size_t n) {
  ArtStream *a = (ArtStream *)jd->device;
  if (a->left >= 0) n = min(n, (size_t)a->left);
  size_t got = 0;
  uint8_t skip[64];
  uint32_t start = millis();
  while (got < n && millis() - start < 8000) {
    int avail = a->s->available();
    if (avail <= 0) {
      if (!a->s->connected()) break;
      delay(2);
      continue;
    }
    size_t want = min((size_t)avail, n - got);
    int r = buf ? a->s->read(buf + got, want) : a->s->read(skip, min(want, sizeof skip));
    if (r > 0) got += r;
  }
  if (a->left >= 0) a->left -= got;
  a->used += got;
  return got;
}

static int artOutput(JDEC *jd, void *bitmap, JRECT *r) {
  artBlock(r->left, r->top, r->right - r->left + 1, r->bottom - r->top + 1, (uint16_t *)bitmap);
  return 1;
}


static bool downloadArt(const String &url) {
  if (!artBuf) return false;
  spotifyClose();
  uint32_t t0 = millis(), blockBefore = ESP.getMaxAllocHeap();
  WiFiClientSecure client;
  client.setCACert(SPOTIFY_CAS);
  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(10000);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != 200) {
    char tlsErr[80] = "";
    client.lastError(tlsErr, sizeof tlsErr);
    logf("Album art -> %d (%s) heap %u, largest block %u\n", code, tlsErr, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    http.end();
    return false;
  }
  int size = http.getSize();
  ArtStream stream = {http.getStreamPtr(), size, 0};
  uint8_t *pool = TJpgDec.workspace;  // the library's own buffer, which it doesn't use here
  JDEC jd = {};  // must start cleared: jd_prepare keeps its byte-swap flag, which garbage would turn on
  JRESULT r = jd_prepare(&jd, artInput, pool, TJPGD_WORKSPACE_SIZE, &stream);
  if (r == JDR_OK) {
    // Smallest scale that still covers the square (1/1, 1/2, 1/4, 1/8), then crop the middle.
    uint8_t scale = 0;
    while (scale < 3 && (jd.width >> (scale + 1)) >= ART && (jd.height >> (scale + 1)) >= ART) scale++;
    artOffX = ((jd.width >> scale) - ART) / 2;
    artOffY = ((jd.height >> scale) - ART) / 2;
    artLoadedUrl = "";   // the buffer no longer holds the previous cover
    artDecoding = true;  // the screen shows the placeholder meanwhile
    for (int i = 0; i < ART * ART; i++) artBuf[i] = c565(0x1D232A);
    r = jd_decomp(&jd, artOutput, scale);
    artDecoding = false;
  }
  logf("Album art %s (jpeg result %d): %d of %d bytes in %lu ms, largest block %u before, %u now, sum %08x\n",
       r == JDR_OK ? "ok" : "FAILED", (int)r, stream.used, size, millis() - t0, blockBefore, ESP.getMaxAllocHeap(),
       (unsigned)artChecksum());
  http.end();
  return r == JDR_OK;
}

// Called by the fetch task. `every` is how often to check (0 = don't).
void spotifyTick(uint32_t every) {
  static uint32_t lastPoll = 0, lastQueue = 0, lastPlaying = 0;
  static String lastUri, lastNext, failedArt;
  static uint32_t failedAt = 0, songEndsAt = 0;
  uint32_t now = millis();
  if (!spotifyEnabled() || every == 0 || (int32_t)(now - spotifyWaitUntil) < 0) return spotifyClose();
  // Poll on the usual interval, and also right when the current song should end,
  // so the next one shows up without waiting for the next regular check.
  bool songOver = songEndsAt && (int32_t)(now - songEndsAt) >= 0;
  if (lastPoll && now - lastPoll < every && !songOver) return;
  songEndsAt = 0;
  lastPoll = now;

  JsonDocument filter;
  filter["is_playing"] = true;
  filter["progress_ms"] = true;
  JsonObject item = filter["item"].to<JsonObject>();
  for (const char *k : {"name", "uri", "duration_ms", "type"}) item[k] = true;
  item["artists"][0]["name"] = true;
  item["album"]["name"] = true;
  item["album"]["images"][0]["url"] = true;
  item["album"]["images"][0]["width"] = true;
  item["show"]["name"] = true;
  item["show"]["images"][0]["url"] = true;
  item["show"]["images"][0]["width"] = true;
  item["images"][0]["url"] = true;
  item["images"][0]["width"] = true;

  JsonDocument d;
  int code = spotifyGet("/me/player/currently-playing?additional_types=episode&market=from_token", d, filter);
  if (code != 200 && code != 204) return;  // keep showing what we had

  Track t;
  t.ok = true;
  t.at = millis();
  JsonObject it = d["item"];
  if (code == 200 && !it.isNull()) {
    t.active = true;
    t.playing = d["is_playing"] | false;
    t.progress = d["progress_ms"] | 0;
    t.duration = it["duration_ms"] | 0;
    t.title = (const char *)(it["name"] | "");
    t.uri = (const char *)(it["uri"] | "");
    JsonArrayConst images;
    if (String((const char *)(it["type"] | "")) == "episode") {
      t.artist = (const char *)(it["show"]["name"] | "");
      images = it["images"].as<JsonArrayConst>();
      if (!images.size()) images = it["show"]["images"].as<JsonArrayConst>();
    } else {
      t.artist = joinNames(it["artists"].as<JsonArrayConst>());
      t.album = (const char *)(it["album"]["name"] | "");
      images = it["album"]["images"].as<JsonArrayConst>();
    }
    // Smallest image that is still at least ART px (Spotify has 640, 300, 64).
    int best = 0;
    for (JsonObjectConst im : images) {
      int w = im["width"] | 0;
      const char *u = im["url"];
      if (!u) continue;
      bool better = t.artUrl == "" || (w >= ART && (best < ART || w < best)) || (best < ART && w > best);
      if (better) t.artUrl = u, best = w;
    }
  }
  if (t.playing) lastPlaying = t.at;
  t.lastPlaying = lastPlaying;
  if (t.playing && t.duration > t.progress) songEndsAt = t.at + (t.duration - t.progress) + 800;

  // Album art first, then show the new song (title and cover change together),
  // then fetch what's up next, which is slower.
  if (t.artUrl != "" && t.artUrl != artLoadedUrl && (t.artUrl != failedArt || millis() - failedAt > 60000)) {
    if (downloadArt(t.artUrl)) artLoadedUrl = t.artUrl, failedArt = "", artGlow = coverColour();
    else failedArt = t.artUrl, failedAt = millis();
  }
  t.hasArt = t.artUrl != "" && t.artUrl == artLoadedUrl;
  bool newSong = t.uri != lastUri;
  if (newSong) {
    t.next = "";  // the old "up next" is usually this song
    publishTrack(t);
  }

  // What's up next: with each new song, and every 12 s in case the queue changed.
  if (t.active && (newSong || now - lastQueue > 12000)) {
    lastQueue = now;
    JsonDocument qf, q;
    qf["queue"][0]["name"] = true;
    qf["queue"][0]["artists"][0]["name"] = true;
    qf["queue"][0]["show"]["name"] = true;
    if (newSong) lastNext = "";
    int qc = spotifyGet("/me/player/queue", q, qf);
    if (qc == 200) lastNext = "";  // if the request failed, keep showing the last answer
    if (qc == 200 && !q["queue"].size()) logf("Spotify queue: empty\n");
    if (qc == 200 && q["queue"].size()) {
      JsonObject n = q["queue"][0];
      String who = n["artists"].size() ? joinNames(n["artists"].as<JsonArrayConst>()) : String((const char *)(n["show"]["name"] | ""));
      lastNext = String((const char *)(n["name"] | "")) + (who.length() ? "  -  " + who : "");
    }
  }
  t.next = lastNext;
  lastUri = t.uri;
  static String lastLog;
  String state = String(t.active ? (t.playing ? "playing" : "paused") : "nothing playing") + (t.hasArt ? ", album art ok" : "") +
                 (t.next != "" ? ", up next ok" : "");
  if (state + t.uri != lastLog) logf("Spotify: %s\n", state.c_str()), lastLog = state + t.uri;
  publishTrack(t);
}

// ------------------------------------------------------------- drawing --

// The FreeSans fonts only have plain ASCII: turn accented letters into plain
// ones and drop what can't be shown (emoji, other alphabets). Korean, Japanese
// and Chinese are kept, for the pixel fonts in wide_text.ino.
String cleanText(const String &in) {
  static const char *LATIN1 = "AAAAAA_CEEEEIIIIDNOOOOOxOUUUUY__aaaaaa_ceeeeiiiidnooooo/ouuuuy_y";
  static const char *LATIN_A = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  String out;
  const uint8_t *p = (const uint8_t *)in.c_str();
  while (*p) {
    const uint8_t *from = p;
    uint32_t cp = utf8Next(p);
    if (cp < 0x80) out += (char)cp;
    else if (isWideChar(cp)) out.concat((const char *)from, p - from);
    else if (cp == 0xC6) out += "AE";
    else if (cp == 0xE6) out += "ae";
    else if (cp == 0xDE) out += "Th";
    else if (cp == 0xFE) out += "th";
    else if (cp == 0xDF) out += "ss";
    else if (cp == 0x152) out += "OE";
    else if (cp == 0x153) out += "oe";
    else if (cp >= 0xC0 && cp <= 0xFF) out += LATIN1[cp - 0xC0];
    else if (cp >= 0x100 && cp <= 0x17F) out += LATIN_A[cp - 0x100];
    else if (cp == 0x2018 || cp == 0x2019 || cp == 0xB4) out += '\'';
    else if (cp == 0x201C || cp == 0x201D) out += '"';
    else if (cp == 0x2013 || cp == 0x2014) out += '-';
    else if (cp == 0x2026) out += "...";
    else if (cp == 0xA0) out += ' ';
  }
  while (out.indexOf("  ") >= 0) out.replace("  ", " ");
  out.trim();
  return out;
}

bool wrapBold = false;  // wide text is measured as bold (for titles)
int (*wrapMeasure)(const String &) = nullptr;  // text width for wrapText; nullptr = the band's current font
static int wrapWidth(const String &s) { return wrapMeasure ? wrapMeasure(s) : band.textWidth(s); }

// Fit `s` into up to maxLines lines of width maxW in the band's current font,
// ending with "..." if it doesn't all fit. Returns the number of lines.
int wrapText(const String &s, int maxW, int maxLines, String *out) {
  if (isWideText(s)) return wrapWide(s, maxW, maxLines, out, wrapBold);
  int n = 0;
  String rest = s;
  rest.trim();
  while (rest.length() && n < maxLines) {
    if (wrapWidth(rest) <= maxW) {
      out[n++] = rest;
      rest = "";
      break;
    }
    int cut = -1;
    for (int i = 1; i <= (int)rest.length(); i++) {
      if (i < (int)rest.length() && rest[i] != ' ') continue;
      if (wrapWidth(rest.substring(0, i)) > maxW) break;
      cut = i;
    }
    if (cut <= 0) {  // one long word: break it where it stops fitting
      cut = 1;
      while (cut < (int)rest.length() && wrapWidth(rest.substring(0, cut + 1)) <= maxW) cut++;
    }
    out[n++] = rest.substring(0, cut);
    rest = rest.substring(cut);
    rest.trim();
  }
  if (rest.length() && n > 0) {
    String &last = out[n - 1];
    while (last.length() && wrapWidth(last + "...") > maxW) last.remove(last.length() - 1);
    last.trim();
    last += "...";
  }
  return n;
}

String fmtDur(uint32_t ms) {
  uint32_t s = ms / 1000;
  char buf[12];
  snprintf(buf, sizeof buf, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  return buf;
}

uint32_t trackPosition(const Track &t) {
  uint32_t p = t.progress + (t.playing ? millis() - t.at : 0);
  return t.duration ? min(p, t.duration) : p;
}

// Album art, its rounded corners and the reflection fading into the background.
static void drawArt(const Grad &g, bool dim) {
  static uint16_t line[ART];
  const uint8_t a = dim ? 140 : 255;  // paused: 55%
  for (int r = 0; r < ART; r++) {
    int y = ART_Y + r;
    if (y < bandY || y >= bandY + bandHeight) continue;
    uint16_t bg = c565(gradAt(g, y));
    for (int i = 0; i < ART; i++) line[i] = a == 255 ? artBuf[r * ART + i] : tft.alphaBlend(a, artBuf[r * ART + i], bg);
    int inset = (r == 0 || r == ART - 1) ? 2 : (r == 1 || r == ART - 2) ? 1 : 0;
    for (int i = 0; i < inset; i++) line[i] = line[ART - 1 - i] = bg;
    band.pushImage(ART_X, by(y), ART, 1, line);
  }
  for (int r = 0; r < REFL; r++) {
    int y = ART_Y + ART + 2 + r;
    if (y < bandY || y >= bandY + bandHeight) continue;
    uint16_t bg = c565(gradAt(g, y));
    uint8_t ra = (uint8_t)(82 * (1 - (r + 0.5f) / REFL) * (dim ? 0.55f : 1));  // .32 at the edge
    const uint16_t *src = &artBuf[(ART - 1 - r) * ART];
    for (int i = 0; i < ART; i++) line[i] = tft.alphaBlend(ra, src[i], bg);
    band.pushImage(ART_X, by(y), ART, 1, line);
  }
}

static void drawNoArt() {
  band.fillRoundRect(ART_X, by(ART_Y), ART, ART, 4, c565(0x1D232A));
  uint16_t c = c565(0x3A424C);  // a simple music note
  int cx = ART_X + ART / 2;
  band.fillEllipse(cx - 10, by(ART_Y + 92), 15, 11, c);
  band.fillRect(cx + 1, by(ART_Y + 38), 5, 56, c);
  band.fillTriangle(cx + 1, by(ART_Y + 38), cx + 26, by(ART_Y + 56), cx + 1, by(ART_Y + 58), c);
}

// One line of text at baseline y: FreeSans for Latin text, the pixel fonts for wide text.
static void line(const String &s, int x, int y, uint32_t col, const GFXfont *f) {
  if (isWideText(s)) drawWide(s, x, y, col, f == &FreeSansBold12pt7b);
  else text(s, x, y, col, f, L_BASELINE);
}

void drawMusic(const Track &t, time_t now, uint32_t ms) {
  const Grad &g = BUS_BG;
  const bool idle = !t.active;
  const bool paused = t.active && !t.playing;
  const int infoW = W - INFO_X - 8;

  // Lay out the text once for this frame.
  String title[3], artist[1], album[2];
  int nTitle, nArtist = 0, nAlbum = 0;
  band.setFreeFont(&FreeSansBold12pt7b);
  wrapBold = true;
  if (t.error != "") nTitle = wrapText("Spotify needs reconnecting", infoW, 3, title);
  else if (idle) nTitle = wrapText(t.ok ? "Nothing playing" : "Checking Spotify", infoW, 3, title);
  else nTitle = wrapText(cleanText(t.title), infoW, 3, title);
  wrapBold = false;
  band.setFreeFont(&FreeSans9pt7b);
  if (t.error != "") nAlbum = wrapText("Run spotify_login.py on the PC, then upload again", infoW, 2, album);
  else if (!idle) {
    nArtist = wrapText(cleanText(t.artist), infoW, 1, artist);
    nAlbum = wrapText(cleanText(t.album), infoW, 2, album);
  }
  String next;
  if (!idle && t.next != "") {
    band.setFreeFont(&FreeSansBold9pt7b);
    int labelW = band.textWidth("UP NEXT") + 8;
    band.setFreeFont(&FreeSans9pt7b);
    String one[1];
    if (wrapText(cleanText(t.next), W - 16 - labelW, 1, one)) next = one[0];
  }
  uint32_t pos = trackPosition(t);

  for (int y0 = 0; y0 < H; y0 += BAND_H) {
    beginBand(y0, BAND_H, g);

    // Header: three little level bars, NOW PLAYING / PAUSED, and the time.
    int lx = 8;
    if (!idle) {
      for (int i = 0; i < 3; i++) {
        float lv = paused ? 0.3f : 0.55f + 0.45f * sinf(ms / 1000.0f * (1.3f + 0.4f * i) + i * 2.1f);
        int bh = max(2, (int)(10 * lv));
        band.fillRect(8 + i * 4, by(19 - bh), 2, bh, c565(paused ? MUTED : LIVE_C));
      }
      lx = 24;
    }
    text(paused ? "PAUSED" : "NOW PLAYING", lx, 14, paused ? MUTED : LABEL, &FreeSansBold9pt7b, ML_DATUM);
    if (clockSet()) text(fmtTime(now), W - 8, 14, MUTED, &FreeSans9pt7b, MR_DATUM);

    // Album art on the left
    if (t.hasArt && !idle && !artDecoding) drawArt(g, paused);
    else drawNoArt();

    // Title, artist, album on the right
    int y = ART_Y + 17;
    for (int i = 0; i < nTitle; i++, y += 22) line(title[i], INFO_X, y, INK, &FreeSansBold12pt7b);
    for (int i = 0; i < nArtist; i++, y += 19) line(artist[i], INFO_X, y, SECOND, &FreeSans9pt7b);
    y += 2;
    for (int i = 0; i < nAlbum; i++, y += 18) line(album[i], INFO_X, y, MUTED, &FreeSans9pt7b);

    if (!idle) {
      // Progress: time played, bar, length
      const int py = 207;
      band.setTextFont(2);
      band.setTextColor(c565(MUTED));
      band.setTextDatum(ML_DATUM);
      band.drawString(fmtDur(pos), 8, by(py));
      band.setTextDatum(MR_DATUM);
      band.drawString(fmtDur(t.duration), W - 8, by(py));
      int bx = 46, bw = W - 92;
      band.fillRoundRect(bx, by(py - 2), bw, 4, 2, c565(IDLE));
      if (t.duration) {
        int fw = (int)((uint64_t)bw * pos / t.duration);
        if (fw > 0) band.fillRoundRect(bx, by(py - 2), max(fw, 4), 4, 2, c565(paused ? MUTED : INK));
      }
      // Up next, along the bottom
      if (next != "") {
        text("UP NEXT", 8, 228, MUTED, &FreeSansBold9pt7b, ML_DATUM);
        band.setFreeFont(&FreeSansBold9pt7b);
        int nx = 8 + band.textWidth("UP NEXT") + 8;
        if (isWideText(next)) drawWide(next, nx, 234, SECOND, false);
        else text(next, nx, 228, SECOND, &FreeSans9pt7b, ML_DATUM);
      }
    }
    endBand();
  }
}
