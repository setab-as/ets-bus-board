// Korean, Japanese and Chinese text, drawn with the GNU Unifont pixel fonts
// that come with U8g2_for_Adafruit_GFX. Text in Latin letters keeps the
// smoother FreeSans fonts; only text with these scripts is drawn here.
//
// Coverage: every common Hangul syllable (2350), kana, about 3450 kanji and
// 900 more simplified Chinese characters. Anything missing shows as a box.
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>

// Lets the U8g2 font code draw into the strip sprite.
class BandCanvas : public Adafruit_GFX {
 public:
  BandCanvas() : Adafruit_GFX(W, BAND_H) {}
  void drawPixel(int16_t x, int16_t y, uint16_t c) override { band.drawPixel(x, y, c); }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override { band.drawFastHLine(x, y, w, c); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override { band.drawFastVLine(x, y, h, c); }
};
static BandCanvas bandCanvas;
static U8G2_FOR_ADAFRUIT_GFX u8f;

// Tried in order for each character. Japanese first: it has the most kanji,
// and most of them are shared with Chinese.
static const uint8_t *const WIDE_FONTS[] = {u8g2_font_unifont_t_japanese3, u8g2_font_unifont_t_korean2,
                                            u8g2_font_unifont_t_chinese3};
static const int MISSING_W = 12;  // width of the box drawn for a missing character

static void wideInit() {
  static bool ready = false;
  if (ready) return;
  u8f.begin(bandCanvas);
  u8f.setFontMode(1);  // transparent: only the letters are drawn
  ready = true;
}

// Decodes one UTF-8 character and advances p. 4-byte characters (emoji) come back as 0x10000.
uint32_t utf8Next(const uint8_t *&p) {
  uint32_t cp;
  if (*p < 0x80) cp = *p++;
  else if ((*p & 0xE0) == 0xC0 && p[1]) cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F), p += 2;
  else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F), p += 3;
  else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) cp = 0x10000, p += 4;
  else cp = 0xFFFD, p++;
  return cp;
}

// Hangul, kana, CJK punctuation and ideographs, full-width forms.
bool isWideChar(uint32_t cp) {
  return (cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFFEF);
}

// Text cleaned by cleanText() is plain ASCII unless it has one of these scripts.
bool isWideText(const String &s) {
  for (const char *p = s.c_str(); *p; p++)
    if ((uint8_t)*p >= 0x80) return true;
  return false;
}

// Picks the first font that has the character and leaves it selected.
static bool selectFontFor(uint32_t cp) {
  for (const uint8_t *f : WIDE_FONTS) {
    u8f.setFont(f);
    if (u8g2_IsGlyph(&u8f.u8g2, cp)) return true;
  }
  return false;
}

static int wideCharWidth(uint32_t cp, bool bold) {
  if (!selectFontFor(cp)) return MISSING_W;
  return u8g2_GetGlyphWidth(&u8f.u8g2, cp) + (bold ? 1 : 0);
}

int wideWidth(const String &s, bool bold) {
  wideInit();
  int w = 0;
  const uint8_t *p = (const uint8_t *)s.c_str();
  while (*p) w += wideCharWidth(utf8Next(p), bold);
  return w;
}

// Removes the last character (all of its UTF-8 bytes).
static void popChar(String &s) {
  int i = s.length() - 1;
  while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--;
  s.remove(max(i, 0));
}

// Like wrapText(), for wide text. Breaks at a space when there is one in the
// second half of the line (Korean puts spaces between words), otherwise
// between any two characters, as Japanese and Chinese allow.
int wrapWide(const String &s, int maxW, int maxLines, String *out, bool bold) {
  wideInit();
  int n = 0;
  const uint8_t *p = (const uint8_t *)s.c_str();
  while (*p == ' ') p++;
  while (*p && n < maxLines) {
    const uint8_t *start = p, *space = nullptr;
    int w = 0;
    while (*p) {
      const uint8_t *q = p;
      uint32_t cp = utf8Next(q);
      int cw = wideCharWidth(cp, bold);
      if (w + cw > maxW && p > start) break;
      if (cp == ' ' && w > maxW / 2) space = p;
      w += cw;
      p = q;
    }
    const uint8_t *end = p;
    if (*p && space) end = space, p = space;
    String line;
    line.concat((const char *)start, end - start);
    line.trim();
    out[n++] = line;
    while (*p == ' ') p++;
  }
  if (*p && n > 0) {  // more text than lines: end with "..."
    String &last = out[n - 1];
    while (last.length() && wideWidth(last + "...", bold) > maxW) popChar(last);
    last.trim();
    last += "...";
  }
  return n;
}

// Draws wide text with its baseline at screen row y. Bold is drawn twice, one pixel apart.
void drawWide(const String &s, int x, int y, uint32_t col, bool bold) {
  int base = by(y);
  if (base + 3 < 0 || base - 16 >= bandHeight) return;  // not in this strip
  wideInit();
  uint16_t c = c565(col);
  u8f.setForegroundColor(c);
  const uint8_t *p = (const uint8_t *)s.c_str();
  while (*p) {
    uint32_t cp = utf8Next(p);
    if (!selectFontFor(cp)) {
      band.drawRect(x + 2, base - 12, MISSING_W - 4, 13, c);
      x += MISSING_W;
      continue;
    }
    int adv = u8f.drawGlyph(x, base, cp);
    if (bold) u8f.drawGlyph(x + 1, base, cp), adv++;
    x += adv;
  }
}
