// Screen and touch test for the ELEGOO 2.8" ESP32 display (E32R28T, CYD type).
//
// Display: TFT_eSPI with the settings in build_opt.h (ILI9341_2 driver),
// the same as the community projects for this board.
// Touch: XPT2046 on its own SPI pins.
//
// Shows labelled colour bars and draws a dot wherever you press, with the
// raw touch numbers, which we use to line touch up with the screen.

#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

// Landscape with the USB port on the left.
const int ROTATION = 3;

TFT_eSPI tft;
SPIClass touchSpi(VSPI);
XPT2046_Touchscreen touch(33, 36);  // CS, IRQ

void draw() {
  struct Bar { uint16_t color; const char *name; };
  const Bar bars[] = {
    {TFT_RED, "RED"}, {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"},
    {TFT_WHITE, "WHITE"}, {TFT_BLACK, "BLACK"},
  };
  const int w = tft.width() / 5;
  tft.setTextDatum(MC_DATUM);
  for (int i = 0; i < 5; i++) {
    tft.fillRect(i * w, 0, w, 120, bars[i].color);
    tft.setTextColor(i == 3 ? TFT_BLACK : TFT_WHITE);
    tft.drawString(bars[i].name, i * w + w / 2, 60, 2);
  }
  tft.fillRect(0, 120, tft.width(), tft.height() - 120, TFT_DARKGREY);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_WHITE);
  tft.drawString("Screen test", 8, 130, 4);
  tft.drawString("Press with a fingernail to draw a dot", 8, 165, 2);
}

void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setRotation(ROTATION);
  draw();

  touchSpi.begin(25, 39, 32, 33);  // CLK, MISO, MOSI, CS
  touch.begin(touchSpi);
  touch.setRotation(ROTATION);
  Serial.println("screen test ready");
}

void loop() {
  if (!touch.touched()) return;
  TS_Point p = touch.getPoint();
  // Rough mapping from raw touch numbers to the screen; refined later.
  int x = constrain(map(p.x, 200, 3900, 0, tft.width()), 0, tft.width() - 1);
  int y = constrain(map(p.y, 240, 3800, 0, tft.height()), 0, tft.height() - 1);
  tft.fillCircle(x, y, 4, TFT_YELLOW);
  char buf[48];
  snprintf(buf, sizeof buf, "raw %4d %4d -> %3d %3d   ", p.x, p.y, x, y);
  tft.fillRect(0, 216, tft.width(), 24, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE);
  tft.drawString(buf, 8, 220, 2);
  Serial.println(buf);
  delay(15);
}
