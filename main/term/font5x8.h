// font5x8.h — vendored X11 misc-fixed 5x8 bitmap. Do not edit the tables.
//
// Source: X11 misc-fixed 5x8 (public domain). ASCII 0x20..0x7E only. The
// bitmap table is the vendored form of that face. It drives the 8-pixel
// status strip below the terminal grid.
#pragma once

#include <stdint.h>

#define STATUS_FONT_W 5
#define STATUS_FONT_H 8
#define STATUS_FONT_FIRST 0x20
#define STATUS_FONT_LAST  0x7E
#define STATUS_FONT_COUNT 95

extern const uint8_t font5x8_ascii[STATUS_FONT_COUNT * STATUS_FONT_H];
