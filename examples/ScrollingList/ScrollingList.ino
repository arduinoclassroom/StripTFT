// StripTFT: a list with a gliding selection, moved by one button.
// Once nothing moves, nothing is sent to the display.
#include <StripTFT.h>
#include <Fonts/FreeSans9pt7b.h>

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
const int ButtonPin = 0;   // the BOOT button on most boards

StripTFT tft;

const char* const Items[] = {"Now playing", "Library", "Podcasts", "Music", "Bluetooth",
                             "Wi-Fi", "Brightness", "Sleep timer", "About"};
const int Count = sizeof(Items) / sizeof(Items[0]), Row = 28, Top = 34;
int selected = 0;
float scrollY = 0, barY = 0;

void setup() {
  Serial.begin(115200);
  pinMode(ButtonPin, INPUT_PULLUP);
  if (!tft.begin(display(), 1)) {
    Serial.println("Display did not start: check the pins");
    while (true) delay(1000);
  }
}

void readButton() {
  static bool wasDown = false;
  static uint32_t changedAt = 0;
  bool down = digitalRead(ButtonPin) == LOW;
  if (down == wasDown || millis() - changedAt < 40) return;
  wasDown = down;
  changedAt = millis();
  if (down) selected = (selected + 1) % Count;
}

void loop() {
  readButton();
  tft.frame([] {
    const int visible = tft.height() - Top;
    float wanted = constrain(selected * Row - visible / 2 + Row / 2, 0, max(0, Count * Row - visible));
    tft.glide(scrollY, wanted);
    tft.glide(barY, selected * Row, 200);

    tft.setFont(&FreeSans9pt7b);
    tft.setTextColor(0xFFFF);
    tft.setCursor(12, 20);
    tft.print("Menu");
    tft.fillRect(8, 28, tft.width() - 16, 2, 0x24DF);

    tft.setClip(0, Top, tft.width(), visible);   // rows disappear under the heading
    tft.fillRoundRect(8, Top + barY - scrollY, tft.width() - 16, Row - 2, 7, 0x24DF);
    for (int i = 0; i < Count; ++i) {
      int y = Top + i * Row - (int)scrollY;
      if (!tft.shows(y, Row)) continue;   // saves time
      tft.setCursor(20, y + 18);
      tft.print(Items[i]);
    }
    tft.clearClip();
  });
  delay(1);
}
