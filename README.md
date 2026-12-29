# StripTFT

Smooth, flicker-free animation on SPI colour TFTs with an ESP32, without a full
frame buffer, by **Oshan Dissanayaka**.

A 320x240 frame needs 150 KB of RAM, which an ESP32 with Wi-Fi or Bluetooth
running usually doesn't have. StripTFT needs about **25 KB**:

- Your drawing code runs once per **strip** (16 rows), with normal full-screen coordinates.
- One strip is sent by **DMA** while the next one is drawn.
- Rows that look the same as before are **not sent**. A still screen costs no bus time.

You draw with the **Adafruit GFX** commands you already know.

| BouncingBalls | ScrollingList |
|---|---|
| ![Balls](extras/screenshots/bouncing_balls.png) | ![List](extras/screenshots/scrolling_list.png) |

Both pictures come from the example sketches, run on a simulated display.

```cpp
#include <StripTFT.h>
StripTFT tft;

void setup() {
  StripTFTConfig c = StripTFTPanels::ST7789_172x320();
  c.sck = 18; c.mosi = 23; c.cs = 21; c.dc = 22;
  tft.begin(c, 1);          // 1 = landscape
}

void loop() {
  int x = millis() / 5 % 320;
  tft.frame([&] {
    tft.fillCircle(x, 86, 20, 0xF800);
  });
  delay(1);
}
```

## The one rule

The code inside `frame()` runs **several times per frame**, once per strip. So:

- Change positions *before* `frame()`, or inside it only when `tft.firstPass()` is true.
- Use `tft.frameMs()` inside it instead of `millis()`, or the strips won't match.
- `tft.glide(value, target)` moves a pixel value smoothly and follows the rule by itself.

Drawing outside `frame()` does nothing.

## Displays

| Settings | Display | Status |
|---|---|---|
| `ST7789_172x320` | 1.47" | tested on real hardware (ESP32-WROVER) |
| `ST7789_240x320`, `ST7789_240x240`, `ST7789_135x240` | 2.0", 1.3" / 1.54", 1.14" | not tried on real hardware yet |
| `ST7735_128x160`, `ST7735_80x160` | 1.8", 0.96" | not tried on real hardware yet |
| `ILI9341_240x320` | 2.4", 2.8", 3.2" | not tried on real hardware yet |

Modules differ. If red and blue are swapped, change `bgr`. If the picture looks
like a negative, change `inverted`. If it is shifted, change `offsetX` / `offsetY`.
If it is disturbed, lower `frequency`.

**Boards:** tested on an ESP32 (WROVER). The examples also compile for the ESP32-S3 and ESP32-C3, which are
not tried on real hardware yet. Needs version 3 of the ESP32 board package.

## Speed

Measured on an ESP32-WROVER with the 1.47" display at 40 MHz, landscape:

| | Frames per second |
|---|---|
| Scrolling list | 66 |
| Ten bouncing balls | 45 |
| Every row changes | 41 |

## Commands

| | |
|---|---|
| `begin(config, rotation)` | starts the display; `false` if it can't |
| `frame(draw, background)` | draws one frame |
| `frameRows(top, bottom, draw, background)` | draws only the strips that hold these rows |
| `firstPass()`, `frameMs()`, `deltaMs()` | for animation inside `draw` |
| `glide(value, target, ms)` | moves a value in pixels smoothly; `true` while it moves |
| `shows(y, h)` | whether these rows are in the strip being drawn; skip slow drawing if not |
| `setClip(x, y, w, h)`, `clearClip()` | limits drawing to a rectangle |
| `drawImage(x, y, pixels, w, h)` | RGB565 picture |
| `setBacklight(0..255)`, `setRotation(0..3)` | |
| `redrawAll()`, `waitDone()` | send every row next time; wait until all is sent |
| `takeStats()` | frames, drawing time, waiting time, rows sent |

## An SD card on the same wires

StripTFT uses the ESP-IDF SPI driver. The Arduino `SD` library does not, so the
two must **not** share one SPI bus: give the card its own pins. A card that is
mounted with ESP-IDF's `esp_vfs_fat_sdspi_mount()` can share the bus; set the
same `host` and `miso`, and mount the card first.

## License

MIT
