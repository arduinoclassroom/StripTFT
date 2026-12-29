// StripTFT: ten balls that bounce around without flicker.
// Everything is drawn again in every frame; no need to erase anything.
#include <StripTFT.h>

// ---- your display and pins
StripTFTConfig display() {
  StripTFTConfig c = StripTFTPanels::ST7789_172x320();   // other modules: see StripTFT.h
  c.sck = 18;
  c.mosi = 23;
  c.cs = 21;
  c.dc = 22;
  c.rst = -1;         // -1 if not connected
  c.backlight = -1;   // -1 if not connected
  return c;
}

StripTFT tft;

struct Ball { float x, y, dx, dy; int r; uint16_t color; } balls[10];
const uint16_t Colors[] = {0xF800, 0xFD20, 0xFFE0, 0x07E0, 0x07FF, 0x24DF, 0xF81F};

void setup() {
  Serial.begin(115200);
  if (!tft.begin(display(), 1)) {   // 1 = landscape
    Serial.println("Display did not start: check the pins");
    while (true) delay(1000);
  }
  for (int i = 0; i < 10; ++i) {
    int r = random(8, 22);
    balls[i] = {(float)random(r, tft.width() - r), (float)random(r, tft.height() - r),
                random(60, 160) / 1000.0f, random(60, 160) / 1000.0f, r, Colors[i % 7]};
  }
}

void loop() {
  tft.frame([] {
    if (tft.firstPass()) {   // move once per frame, not once per strip
      for (Ball& b : balls) {
        b.x += b.dx * tft.deltaMs();
        b.y += b.dy * tft.deltaMs();
        if (b.x < b.r) b.dx = fabsf(b.dx);
        if (b.x > tft.width() - b.r) b.dx = -fabsf(b.dx);
        if (b.y < b.r) b.dy = fabsf(b.dy);
        if (b.y > tft.height() - b.r) b.dy = -fabsf(b.dy);
      }
    }
    for (Ball& b : balls)
      if (tft.shows(b.y - b.r, 2 * b.r + 1)) tft.fillCircle(b.x, b.y, b.r, b.color);
    tft.setCursor(8, 8);
    tft.setTextSize(2);
    tft.setTextColor(0xFFFF);
    tft.print("StripTFT");
  }, 0x0841);   // the background colour
  delay(1);
}
