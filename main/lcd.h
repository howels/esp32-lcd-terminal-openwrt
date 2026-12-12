// lcd.h — panel C API. Callers pass landscape 480x320 rectangles.
//
// The JC4832W535 QSPI path does not honour a row window. lcd.cpp therefore
// keeps a full 320x480 framebuffer in PSRAM and sends that whole frame when
// a batch ends. The ESP32-32E ST7796 does honour a window, and that module
// has no PSRAM, so lcd_st7796.cpp draws each rectangle directly.
//
// THREADING INVARIANT: only the `disp` task may call into this module.
// Rendering, touch polling and keyboard drawing all live in `disp`. Do not
// call these from the parser or USB tasks.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Landscape geometry. The panel is natively 320x480; lcd.cpp rotates.
#define LCD_W 480
#define LCD_H 320

esp_err_t lcd_init(void);          // init the panel + backlight (starts at 0%)
int  lcd_width(void);
int  lcd_height(void);

void lcd_backlight_set(int percent);
int  lcd_backlight_get(void);

// Touch is the AXS15231B capacitive controller at I2C 0x3B.
bool        lcd_get_touch(uint16_t *x, uint16_t *y);   // screen coords, rotated
bool        lcd_get_touch_raw(uint16_t *x, uint16_t *y);
const char *lcd_touch_name(void);                      // "AXS15231B" or "none"
uint8_t     lcd_touch_addr(void);
// Axis fix-up for panels whose touch layer is mirrored/rotated relative to the
// display. Useful values with rotation 1: 0 (default), 2, 4, 6. See the
// crosshair diagnostic in main.c.
void        lcd_touch_set_offset_rotation(uint8_t offset);
uint8_t     lcd_touch_get_offset_rotation(void);

// --- Pixel pushing ---------------------------------------------------------
//
// Pixel buffers are byte-swapped RGB565. lcd.cpp stores those values unchanged
// and the QSPI transfer sends the bytes in memory order. Use lcd_rgb565() /
// lcd_rgb() rather than a raw 0xF800 literal.
//
// After either push returns, the caller may reuse the buffer. The S3 path
// has copied it into the framebuffer. The ESP32-32E path has finished the
// SPI DMA that was reading it. lcd_raw_start/lcd_raw_end hold the S3 flush
// until the batch closes.
void lcd_raw_fill(uint16_t color);

void lcd_raw_start(void);
void lcd_raw_end(void);

void lcd_raw_push(const uint16_t *buf, int x, int y, int w, int h);
void lcd_raw_push_dma(const uint16_t *buf, int x, int y, int w, int h);
void lcd_raw_fill_rect(int x, int y, int w, int h, uint16_t color);

// Full-screen indication that the USB host has unplugged. USB suspend does
// not call this. Only the disp task may call it.
void lcd_paint_host_gone(void);

// Send the framebuffer if an earlier flush did not finish. Safe to call
// every display tick; it returns immediately when nothing is pending.
void lcd_flush_pending(void);

// Byte-swapped RGB565 constructors.
static inline uint16_t lcd_rgb565(uint16_t native565)
{
    return (uint16_t)((native565 >> 8) | (native565 << 8));
}
static inline uint16_t lcd_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return lcd_rgb565(v);
}

#ifdef __cplusplus
}
#endif
