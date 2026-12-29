// StripTFT - smooth, flicker-free animation on SPI colour TFTs with an ESP32,
// without a full frame buffer. MIT License, (c) 2026 Oshan Dissanayaka.
//
// A 320x240 frame is 150 KB, more than an ESP32 usually has free. StripTFT
// keeps two small strips instead (20 KB for a 320 pixel wide screen). Your
// drawing code runs once per strip with full-screen coordinates; only what
// falls inside the strip is kept. One strip goes out by DMA while the next is
// drawn, and rows that look the same as before are not sent at all.
//
//   tft.frame([] {
//     tft.fillCircle(x, y, 20, 0xF800);   // any Adafruit GFX command
//   });
//
// Because the code runs several times per frame, move things BEFORE frame(),
// or inside it only when tft.firstPass() is true. tft.glide() does that itself.

#ifndef STRIPTFT_H
#define STRIPTFT_H

#if !defined(ESP32)
#error "StripTFT needs an ESP32 board (it uses the ESP32's SPI DMA driver)."
#endif

#include <Adafruit_GFX.h>
#include <Arduino.h>
#include <driver/spi_master.h>

enum class StripController : uint8_t { ST7789, ST7735, ILI9341 };

struct StripTFTConfig {
  StripController controller = StripController::ST7789;
  // The glass, upright (rotation 0), and where it starts in the controller's
  // memory, which can be larger than the glass.
  int16_t width = 240, height = 320;
  int16_t memoryWidth = 240, memoryHeight = 320;
  int16_t offsetX = 0, offsetY = 0;
  bool inverted = true;   // most IPS glass needs this
  bool bgr = false;       // swap if red and blue are exchanged

  int8_t sck = -1, mosi = -1, cs = -1, dc = -1;
  int8_t rst = -1;        // -1: not connected
  int8_t backlight = -1;  // -1: not connected
  int8_t miso = -1;       // only if another device on this bus needs it

  uint32_t frequency = 40000000;   // lower it if the picture is disturbed
  uint8_t stripRows = 16;          // rows per strip (4..64); RAM = 4 x rows x longest side
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32S2
  spi_host_device_t host = SPI3_HOST;   // Arduino's own SPI object uses SPI2 here
#else
  spi_host_device_t host = SPI2_HOST;   // on the ESP32, Arduino's own SPI object uses SPI3
#endif
};

// Settings of common modules; add your pins to them.
namespace StripTFTPanels {
StripTFTConfig ST7789_240x320();   // 2.0", 2.4", 2.8"
StripTFTConfig ST7789_240x240();   // 1.3", 1.54"
StripTFTConfig ST7789_172x320();   // 1.47"
StripTFTConfig ST7789_135x240();   // 1.14"
StripTFTConfig ST7735_128x160();   // 1.8"
StripTFTConfig ST7735_80x160();    // 0.96"
StripTFTConfig ILI9341_240x320();  // 2.4", 2.8", 3.2"
}  // namespace StripTFTPanels

struct StripStats {
  uint32_t frames = 0;     // since the last takeStats()
  uint32_t drawUs = 0;     // average time per frame spent in your drawing code
  uint32_t waitUs = 0;     // ... and waiting for the display
  uint32_t rowsSent = 0;   // average rows sent per frame
};

class StripTFT : public Adafruit_GFX {
public:
  StripTFT() : Adafruit_GFX(0, 0) {}
  ~StripTFT();

  // False when a pin is missing, there is too little memory or the SPI bus
  // cannot be used.
  bool begin(const StripTFTConfig& config, uint8_t startRotation = 0);

  // Draws one frame: clears it to `background`, runs draw() for every strip
  // and sends the rows that changed.
  template <class Draw>
  void frame(Draw&& draw, uint16_t background = 0) { frameRows(0, height(), draw, background); }

  // The same for the strips that hold rows top .. bottom-1 only. The rest of
  // the screen stays as it is.
  template <class Draw>
  void frameRows(int16_t top, int16_t bottom, Draw&& draw, uint16_t background = 0) {
    if (!openFrame()) return;
    for (int16_t y = 0; y < height(); y += stripRows_) {
      if (y >= bottom || y + stripRows_ <= top) continue;
      openStrip(y, background);
      draw();
      closeStrip();
    }
    closeFrame();
  }

  // ---- inside draw()
  bool firstPass() const { return firstPass_; }   // true once per frame
  uint32_t frameMs() const { return frameMs_; }   // the same for all strips; use it instead of millis()
  uint16_t deltaMs() const { return deltaMs_; }   // time since the last frame (16 after a pause)
  // Whether rows y .. y+h-1 touch this strip. Skip slow drawing when not.
  bool shows(int16_t y, int16_t h) const { return y < stripTop_ + stripHeight_ && y + h > stripTop_; }

  // Moves `value` (in pixels) smoothly to `target`, once per frame. `ms` is about how long
  // the way takes. Returns true while it moves.
  bool glide(float& value, float target, float ms = 300);

  // Drawing outside this rectangle is dropped. Ends with the strip.
  void setClip(int16_t x, int16_t y, int16_t w, int16_t h);
  void clearClip();

  // A 16-bit (RGB565) picture, faster than drawRGBBitmap().
  void drawImage(int16_t x, int16_t y, const uint16_t* pixels, int16_t w, int16_t h);

  // ---- between frames
  void redrawAll() { known_ = false; }   // send every row next time
  void waitDone();                       // until everything has been sent
  void setBacklight(uint8_t level);      // 0..255
  void setRotation(uint8_t rotation) override;
  void invertDisplay(bool inverted) override;
  StripStats takeStats();

  // ---- Adafruit GFX
  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override { fillRect(x, y, w, 1, color); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override { fillRect(x, y, 1, h, color); }
  void fillScreen(uint16_t color) override { fillRect(0, 0, width(), height(), color); }

private:
  StripTFTConfig cfg_;
  spi_device_handle_t spi_ = nullptr;
  bool ready_ = false, busOwned_ = false;

  uint8_t* memory_[2] = {};      // the two strips
  uint16_t* strip_ = nullptr;    // the one being drawn
  uint8_t slot_ = 0;             // ... and its number
  int16_t stripRows_ = 16;
  int16_t stripTop_ = 0, stripHeight_ = 0;
  int16_t clipL_ = 0, clipT_ = 0, clipR_ = 0, clipB_ = 0;

  uint32_t* sums_ = nullptr;     // a checksum of each row the display shows
  bool known_ = false;           // sums_ is valid

  bool firstPass_ = false;
  uint32_t frameMs_ = 0;
  uint16_t deltaMs_ = 16;

  spi_transaction_t* transactions_ = nullptr;   // slotSize_ for each strip
  uint8_t slotSize_ = 0;
  uint8_t pending_[2] = {};
  uint16_t columnStart_ = 0, rowStart_ = 0;     // the glass in the controller's memory

  uint32_t frames_ = 0, drawUs_ = 0, waitUs_ = 0, rowsSent_ = 0, stripStartedUs_ = 0;

  bool openFrame();
  void closeFrame();
  void openStrip(int16_t top, uint16_t background);
  void closeStrip();
  uint32_t rowSum(int16_t row) const;
  void sendRows(int16_t from, int16_t rows);
  void queue(const void* data, size_t bytes, bool isData);
  void wait(uint8_t slot);
  void command(uint8_t code, const uint8_t* data = nullptr, size_t bytes = 0);
  void startController();
  void release();
};

#endif  // STRIPTFT_H
