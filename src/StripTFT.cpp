// StripTFT - see StripTFT.h. MIT License, (c) 2026 Oshan Dissanayaka.

#include "StripTFT.h"

#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <string.h>

namespace {
constexpr size_t ChunkBytes = 4096;   // one transaction, so other devices on the bus wait under 1 ms

// Runs before each transaction: DC low for a command, high for data. The pin
// and the level travel in the transaction's user field.
void IRAM_ATTR setDc(spi_transaction_t* t) {
  const uint32_t user = (uint32_t)(uintptr_t)t->user;
  gpio_set_level((gpio_num_t)(user >> 1), user & 1);
}

inline uint16_t swapped(uint16_t c) { return (uint16_t)(c >> 8 | c << 8); }   // the display's byte order

StripTFTConfig panel(StripController controller, int16_t w, int16_t h, int16_t memoryW, int16_t memoryH, int16_t x,
                     int16_t y, bool inverted, bool bgr) {
  StripTFTConfig c;
  c.controller = controller;
  c.width = w;
  c.height = h;
  c.memoryWidth = memoryW;
  c.memoryHeight = memoryH;
  c.offsetX = x;
  c.offsetY = y;
  c.inverted = inverted;
  c.bgr = bgr;
  if (controller == StripController::ST7735) c.frequency = 26666666;
  return c;
}
}  // namespace

namespace StripTFTPanels {
StripTFTConfig ST7789_240x320() { return panel(StripController::ST7789, 240, 320, 240, 320, 0, 0, true, false); }
StripTFTConfig ST7789_240x240() { return panel(StripController::ST7789, 240, 240, 240, 320, 0, 0, true, false); }
StripTFTConfig ST7789_172x320() { return panel(StripController::ST7789, 172, 320, 240, 320, 34, 0, true, false); }
StripTFTConfig ST7789_135x240() { return panel(StripController::ST7789, 135, 240, 240, 320, 52, 40, true, false); }
StripTFTConfig ST7735_128x160() { return panel(StripController::ST7735, 128, 160, 128, 160, 0, 0, false, false); }
StripTFTConfig ST7735_80x160() { return panel(StripController::ST7735, 80, 160, 132, 162, 26, 1, true, true); }
StripTFTConfig ILI9341_240x320() { return panel(StripController::ILI9341, 240, 320, 240, 320, 0, 0, false, true); }
}  // namespace StripTFTPanels

StripTFT::~StripTFT() { release(); }

void StripTFT::release() {
  if (spi_) {
    waitDone();
    spi_bus_remove_device(spi_);
    if (busOwned_) spi_bus_free(cfg_.host);
  }
  spi_ = nullptr;
  ready_ = busOwned_ = false;
  for (uint8_t*& m : memory_) { heap_caps_free(m); m = nullptr; }
  free(sums_);
  sums_ = nullptr;
  heap_caps_free(transactions_);
  transactions_ = nullptr;
}

bool StripTFT::begin(const StripTFTConfig& config, uint8_t startRotation) {
  release();
  cfg_ = config;
  if (cfg_.sck < 0 || cfg_.mosi < 0 || cfg_.cs < 0 || cfg_.dc < 0 || cfg_.width <= 0 || cfg_.height <= 0) return false;
  WIDTH = cfg_.width;
  HEIGHT = cfg_.height;
  stripRows_ = constrain((int)cfg_.stripRows, 4, 64) & ~1;

  // Rows are as long as the longer side in some rotations.
  const int16_t side = max(WIDTH, HEIGHT);
  const size_t bytes = (size_t)side * stripRows_ * 2;
  slotSize_ = 3 + (bytes + ChunkBytes - 1) / ChunkBytes;
  for (uint8_t*& m : memory_) m = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  sums_ = (uint32_t*)calloc(side, sizeof(uint32_t));
  // DMA memory: "internal" alone may be instruction memory, which takes no byte writes.
  transactions_ = (spi_transaction_t*)heap_caps_calloc(2 * slotSize_, sizeof(spi_transaction_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!memory_[0] || !memory_[1] || !sums_ || !transactions_) { release(); return false; }

  spi_bus_config_t bus = {};
  bus.mosi_io_num = cfg_.mosi;
  bus.miso_io_num = cfg_.miso;
  bus.sclk_io_num = cfg_.sck;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = ChunkBytes;
  // "Invalid state" means that another ESP-IDF driver has set the bus up
  // already; the display then shares it.
  const esp_err_t e = spi_bus_initialize(cfg_.host, &bus, SPI_DMA_CH_AUTO);
  if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) { release(); return false; }
  const bool owned = e == ESP_OK;

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = (int)cfg_.frequency;
  dev.mode = 0;
  dev.spics_io_num = cfg_.cs;
  dev.queue_size = 2 * slotSize_;
  dev.pre_cb = setDc;
  dev.flags = SPI_DEVICE_HALFDUPLEX | SPI_DEVICE_NO_DUMMY;
  if (spi_bus_add_device(cfg_.host, &dev, &spi_) != ESP_OK) {
    spi_ = nullptr;
    if (owned) spi_bus_free(cfg_.host);
    release();
    return false;
  }
  busOwned_ = owned;

  pinMode(cfg_.dc, OUTPUT);
  if (cfg_.rst >= 0) {
    pinMode(cfg_.rst, OUTPUT);
    digitalWrite(cfg_.rst, LOW);
    delay(20);
    digitalWrite(cfg_.rst, HIGH);
    delay(120);
  }
  ready_ = true;
  startController();
  setRotation(startRotation);
  frame([] {});   // black before the light goes on
  waitDone();
  command(0x29);   // display on
  delay(20);
  setBacklight(255);
  takeStats();
  return true;
}

void StripTFT::startController() {
  command(0x01);   // software reset
  delay(150);
  command(0x11);   // leave sleep
  delay(120);
  const uint8_t pixelFormat = cfg_.controller == StripController::ST7735 ? 0x05 : 0x55;   // 16 bits per pixel
  command(0x3A, &pixelFormat, 1);
  // The controllers start with usable voltages and gamma after a reset.
  command(cfg_.inverted ? 0x21 : 0x20);
  command(0x13);   // normal mode
  delay(10);
}

void StripTFT::setRotation(uint8_t r) {
  Adafruit_GFX::setRotation(r);   // swaps width() and height()
  r &= 3;
  if (!ready_) return;
  waitDone();
  constexpr uint8_t MY = 0x80, MX = 0x40, MV = 0x20, BGR = 0x08;
  static const uint8_t st7789[4] = {0, MX | MV, MX | MY, MY | MV};
  static const uint8_t st7735[4] = {MX | MY, MY | MV, 0, MX | MV};
  static const uint8_t ili9341[4] = {MX, MV, MY, MX | MY | MV};
  const uint8_t* table = cfg_.controller == StripController::ST7789   ? st7789
                         : cfg_.controller == StripController::ST7735 ? st7735
                                                                      : ili9341;
  const uint8_t madctl = table[r] | (cfg_.bgr ? BGR : 0);
  command(0x36, &madctl, 1);

  // Where the glass starts, counted from the other end when mirrored.
  const uint16_t x = cfg_.offsetX, y = cfg_.offsetY;
  const uint16_t farX = cfg_.memoryWidth - cfg_.width - x, farY = cfg_.memoryHeight - cfg_.height - y;
  switch (r) {
    case 0: columnStart_ = x; rowStart_ = y; break;
    case 1: columnStart_ = y; rowStart_ = farX; break;
    case 2: columnStart_ = farX; rowStart_ = farY; break;
    default: columnStart_ = farY; rowStart_ = x; break;
  }
  // Whole rows are sent, so the columns are set once.
  const uint16_t last = columnStart_ + width() - 1;
  const uint8_t columns[4] = {(uint8_t)(columnStart_ >> 8), (uint8_t)columnStart_, (uint8_t)(last >> 8), (uint8_t)last};
  command(0x2A, columns, 4);
  redrawAll();
}

void StripTFT::invertDisplay(bool inverted) {
  cfg_.inverted = inverted;
  if (ready_) command(inverted ? 0x21 : 0x20);
}

void StripTFT::setBacklight(uint8_t level) {
  if (cfg_.backlight >= 0) analogWrite(cfg_.backlight, level);
}

StripStats StripTFT::takeStats() {
  StripStats s;
  s.frames = frames_;
  if (frames_) {
    s.drawUs = drawUs_ / frames_;
    s.waitUs = waitUs_ / frames_;
    s.rowsSent = rowsSent_ / frames_;
  }
  frames_ = drawUs_ = waitUs_ = rowsSent_ = 0;
  return s;
}

// ---- frames -----------------------------------------------------------------

bool StripTFT::openFrame() {
  if (!ready_ || strip_) return false;   // not started, or frame() inside frame()
  const uint32_t time = millis(), passed = time - frameMs_;
  deltaMs_ = passed > 100 ? 16 : passed;
  frameMs_ = time;
  firstPass_ = true;
  return true;
}

void StripTFT::closeFrame() {
  strip_ = nullptr;
  firstPass_ = false;
  frames_++;
}

void StripTFT::openStrip(int16_t top, uint16_t background) {
  const uint32_t t0 = micros();
  slot_ ^= 1;
  wait(slot_);   // this memory's last strip is out
  stripStartedUs_ = micros();
  waitUs_ += stripStartedUs_ - t0;
  strip_ = (uint16_t*)memory_[slot_];
  stripTop_ = top;
  stripHeight_ = min<int16_t>(stripRows_, height() - top);
  clearClip();
  fillRect(0, stripTop_, width(), stripHeight_, background);
}

void StripTFT::closeStrip() {
  firstPass_ = false;
  if (!known_ && stripTop_ == 0) {   // nothing sent yet: 0 matches no row
    memset(sums_, 0, sizeof(uint32_t) * height());
    known_ = true;
  }
  int16_t from = -1, last = -1;
  for (int16_t r = 0; r < stripHeight_; ++r) {
    const uint32_t sum = rowSum(r);
    if (sum == sums_[stripTop_ + r]) continue;
    sums_[stripTop_ + r] = sum;
    if (from < 0) from = r;
    last = r;
  }
  if (from >= 0) {
    if (width() & 1) from &= ~1;   // DMA wants the data to start at a multiple of 4 bytes
    sendRows(from, last - from + 1);
    rowsSent_ += last - from + 1;
  }
  drawUs_ += micros() - stripStartedUs_;
}

uint32_t StripTFT::rowSum(int16_t row) const {
  const uint16_t* p = strip_ + (int32_t)row * width();
  uint32_t h = 2166136261u;
  if (width() & 1) {
    for (int16_t i = 0; i < width(); ++i) { h = (h ^ p[i]) * 16777619u; h ^= h >> 15; }
  } else {   // two pixels at a time
    const uint32_t* q = (const uint32_t*)p;
    for (int16_t i = 0; i < width() / 2; ++i) { h = (h ^ q[i]) * 16777619u; h ^= h >> 15; }
  }
  return h ? h : 1;
}

bool StripTFT::glide(float& value, float target, float ms) {
  if (!firstPass_ || value == target) return false;
  const float way = target - value;
  // Most of the way quickly, the rest at a steady pace: a plain curve would
  // creep over the last pixels in visible steps.
  float step = way * (1.0f - expf(-4.0f * deltaMs_ / (ms > 1 ? ms : 1)));
  const float least = 0.05f * deltaMs_;   // 50 pixels per second
  if (fabsf(step) < least) step = way > 0 ? least : -least;
  if (fabsf(step) >= fabsf(way)) value = target;
  else value += step;
  return true;
}

// ---- drawing ----------------------------------------------------------------

void StripTFT::setClip(int16_t x, int16_t y, int16_t w, int16_t h) {
  clipL_ = max<int>(x, 0);
  clipR_ = min<int>(x + w, width());
  clipT_ = max<int>(y, stripTop_);
  clipB_ = min<int>(y + h, stripTop_ + stripHeight_);
}

void StripTFT::clearClip() { setClip(0, 0, width(), height()); }

void StripTFT::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (!strip_ || x < clipL_ || x >= clipR_ || y < clipT_ || y >= clipB_) return;
  strip_[(int32_t)(y - stripTop_) * width() + x] = swapped(color);
}

void StripTFT::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (!strip_) return;
  int32_t l = x, t = y, r = (int32_t)x + w, b = (int32_t)y + h;
  if (w < 0) { l = r + 1; r = (int32_t)x + 1; }   // as Adafruit GFX does
  if (h < 0) { t = b + 1; b = (int32_t)y + 1; }
  if (l < clipL_) l = clipL_;
  if (t < clipT_) t = clipT_;
  if (r > clipR_) r = clipR_;
  if (b > clipB_) b = clipB_;
  if (l >= r || t >= b) return;
  const uint16_t ink = swapped(color);
  for (int32_t row = t; row < b; ++row) {
    uint16_t* p = strip_ + (row - stripTop_) * width() + l;
    for (int32_t n = r - l; n; --n) *p++ = ink;
  }
}

void StripTFT::drawImage(int16_t x, int16_t y, const uint16_t* pixels, int16_t w, int16_t h) {
  if (!strip_) return;
  const int32_t l = max<int32_t>(x, clipL_), r = min<int32_t>((int32_t)x + w, clipR_);
  const int32_t t = max<int32_t>(y, clipT_), b = min<int32_t>((int32_t)y + h, clipB_);
  for (int32_t row = t; row < b; ++row) {
    const uint16_t* in = pixels + (row - y) * w + (l - x);
    uint16_t* out = strip_ + (row - stripTop_) * width() + l;
    for (int32_t n = r - l; n > 0; --n) *out++ = swapped(*in++);
  }
}

// ---- sending ----------------------------------------------------------------

void StripTFT::sendRows(int16_t from, int16_t rows) {
  const uint16_t first = rowStart_ + stripTop_ + from, last = first + rows - 1;
  const uint8_t window[4] = {(uint8_t)(first >> 8), (uint8_t)first, (uint8_t)(last >> 8), (uint8_t)last};
  static const uint8_t setRows = 0x2B, writePixels = 0x2C;
  queue(&setRows, 1, false);
  queue(window, 4, true);
  queue(&writePixels, 1, false);
  const uint8_t* p = (const uint8_t*)(strip_ + (int32_t)from * width());
  for (size_t left = (size_t)rows * width() * 2; left;) {
    const size_t n = min(left, ChunkBytes);
    queue(p, n, true);
    p += n;
    left -= n;
  }
}

void StripTFT::queue(const void* data, size_t bytes, bool isData) {
  spi_transaction_t& t = transactions_[slot_ * slotSize_ + pending_[slot_]];
  memset(&t, 0, sizeof(t));
  t.length = bytes * 8;
  if (bytes <= 4) {
    t.flags = SPI_TRANS_USE_TXDATA;
    memcpy(t.tx_data, data, bytes);
  } else {
    t.tx_buffer = data;
  }
  t.user = (void*)(uintptr_t)((uint32_t)cfg_.dc << 1 | (isData ? 1 : 0));
  if (spi_device_queue_trans(spi_, &t, portMAX_DELAY) == ESP_OK) pending_[slot_]++;
  else known_ = false;   // not sent: send everything again next time
}

// The task sleeps while it waits. Transactions finish in the order they were
// queued, whichever strip they belong to.
void StripTFT::wait(uint8_t slot) {
  while (pending_[slot]) {
    spi_transaction_t* done;
    if (spi_device_get_trans_result(spi_, &done, portMAX_DELAY) != ESP_OK) return;
    pending_[done >= transactions_ + slotSize_ ? 1 : 0]--;
  }
}

void StripTFT::waitDone() {
  if (!spi_) return;
  wait(0);
  wait(1);
}

void StripTFT::command(uint8_t code, const uint8_t* data, size_t bytes) {
  waitDone();   // a polled transaction may not mix with queued ones
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA;
  t.length = 8;
  t.tx_data[0] = code;
  t.user = (void*)(uintptr_t)((uint32_t)cfg_.dc << 1);
  spi_device_polling_transmit(spi_, &t);
  if (!bytes) return;
  memset(&t, 0, sizeof(t));
  t.flags = SPI_TRANS_USE_TXDATA;   // never more than 4 bytes
  t.length = bytes * 8;
  memcpy(t.tx_data, data, bytes);
  t.user = (void*)(uintptr_t)((uint32_t)cfg_.dc << 1 | 1);
  spi_device_polling_transmit(spi_, &t);
}
