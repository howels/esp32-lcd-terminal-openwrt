// board_pins.h — pins and the landscape grid.
//
// CONFIG_IDF_TARGET_ESP32S3 is the Guition JC4832W535 (AXS15231B, USB CDC).
// CONFIG_IDF_TARGET_ESP32 is the LCDWiki 3.5 inch ESP32-32E module, SKU
// E32R35T (ST7796, XPT2046, CH340 on UART0). Both glasses are 320x480
// portrait and the terminal uses the same 480x320 landscape grid.
#pragma once

#include "driver/gpio.h"

#define LCD_H_RES_NATIVE   320
#define LCD_V_RES_NATIVE   480

#if CONFIG_IDF_TARGET_ESP32

// LCDWiki pin table. SPI2 (HSPI) default pins match the LCD and the touch.
// Panel reset is the ESP32 EN pin, so the driver uses a software reset.
// GPIO 12 is MISO and a flash-voltage strap; it stays an input.
#define LCD_PIN_CS         15    // active low
#define LCD_PIN_DC         2     // high = data, low = command
#define LCD_PIN_CLK        14
#define LCD_PIN_MOSI       13
#define LCD_PIN_MISO       12
#define LCD_PIN_BL         27    // backlight, active high

#define TOUCH_PIN_CS       33    // XPT2046, active low
#define TOUCH_PIN_IRQ      36    // input only, active low, no internal pull

// CH340 on UART0. DTR and RTS are the auto-download circuit, not a host signal.
#define UART_PIN_TX        1
#define UART_PIN_RX        3
// 12-bit samples. These ends are a starting map; the crosshair log prints
// the raw values so the ends can be moved without a guess.
#define TOUCH_X_MIN        200
#define TOUCH_X_MAX        3900
#define TOUCH_Y_MIN        200
#define TOUCH_Y_MAX        3900

#define BOARD_TITLE        "ESP32-32E Serial Terminal"
#define BOARD_HAS_USB_DEVICE 0

#else

// Guition JC4832W535 / JC3248W535 (ESP32-S3, AXS15231B).
// ESPHome names this panel JC4832W535. The Guition silkscreen is JC3248W535.
// Pins match the vendor BSP and the ESPHome qspi_dbi example for this model.

// QSPI display. No reset line. TE is GPIO 38 and is not used.
#define LCD_PIN_CS         45
#define LCD_PIN_CLK        47
#define LCD_PIN_D0         21
#define LCD_PIN_D1         48
#define LCD_PIN_D2         40
#define LCD_PIN_D3         39
#define LCD_PIN_BL         1     // backlight, active high

// Touch, same AXS15231B, I2C.
#define I2C_PORT_NUM       0
#define I2C_PIN_SDA        4
#define I2C_PIN_SCL        8
#define I2C_PIN_TOUCH_INT  3
#define I2C_FREQ_HZ        400000
#define TOUCH_ADDR_AXS15231B 0x3B

#define BOARD_TITLE        "ESP32-S3 Serial Terminal"
#define BOARD_HAS_USB_DEVICE 1

#endif

#define BTN_BOOT_PIN       0

#define TERM_COLS          80
#define TERM_ROWS          24
#define CELL_W             6
#define CELL_H             13

#define GRID_X             0
#define GRID_Y             0
#define GRID_W             (TERM_COLS * CELL_W)   // 480
#define GRID_H             (TERM_ROWS * CELL_H)   // 312

#define STATUS_Y           GRID_H                 // 312
#define STATUS_H           (320 - GRID_H)         // 8

#define KBD_ROWS           4
#define KBD_KEY_H          42
#define KBD_H              (KBD_ROWS * KBD_KEY_H) // 168
#define KBD_Y              (GRID_H - KBD_H)       // 144
#define KBD_UNITS          12
#define KBD_UNIT_W         (GRID_W / KBD_UNITS)   // 40

#define KBD_VISIBLE_ROWS   (KBD_Y / CELL_H)       // 11

#define KBD_POPUP_W        64
#define KBD_POPUP_H        56
