// StripTFT: how fast is it here? Prints frames per second to the Serial Monitor
// (115200) for a small moving part and for a screen where every row changes.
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

void setup() {
  Serial.begin(115200);
  if (!tft.begin(display(), 1)) {
    Serial.println("Display did not start: check the pins");
    while (true) delay(1000);
  }
}

template <class Draw>
void measure(const char* name, Draw draw) {
  tft.takeStats();
  uint32_t start = millis();
  while (millis() - start < 3000) {
    tft.frame(draw);
    delay(1);
  }
  StripStats s = tft.takeStats();
  Serial.printf("%-12s %3u frames/s, drawing %5u us, waiting %5u us, %3u rows sent\n", name,
                (unsigned)(s.frames / 3), (unsigned)s.drawUs, (unsigned)s.waitUs, (unsigned)s.rowsSent);
}

void loop() {
  measure("small part", [] {
    int x = tft.frameMs() / 5 % tft.width();
    tft.fillCircle(x, tft.height() / 2, 10, 0x07FF);
  });
  measure("full screen", [] {
    int shift = tft.frameMs() / 10 % 40;
    for (int x = -40; x < tft.width(); x += 40) tft.fillRect(x + shift, 0, 20, tft.height(), 0x24DF);
  });
  Serial.println();
}
