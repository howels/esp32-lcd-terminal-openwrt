// board_pins.h — Guition JC4832W535 / JC3248W535 (ESP32-S3, AXS15231B).
// ESPHome names this panel JC4832W535. The Guition silkscreen is JC3248W535.
// Pins match the vendor BSP and the ESPHome qspi_dbi example for this model.
#pragma once

#include "driver/gpio.h"

// Portrait native resolution. The terminal is landscape 480x320; lcd.cpp rotates.
#define LCD_H_RES_NATIVE   320
#define LCD_V_RES_NATIVE   480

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

#define BTN_BOOT_PIN       0

// USB-C is the ESP32-S3 PHY (GPIO 19/20). This firmware uses it as CDC-ACM.
// UART0 on header P1 (TX 43, RX 44) carries IDF logs.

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
