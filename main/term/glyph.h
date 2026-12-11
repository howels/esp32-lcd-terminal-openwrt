// glyph.h — codepoint -> bitmap lookup, shared by the renderer and the
// on-screen keyboard (which draws its labels in the same font).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "font5x8.h"
#include "font6x13.h"

// Always returns a valid 13-byte bitmap; unmapped codepoints get glyph 0, the
// hollow box. Never NULL. This is the 6x13 face, used by the keyboard.
const uint8_t *font_glyph(uint16_t cp, bool bold);

// One terminal face. `bold` is NULL when the face has no designed bold; the
// renderer then thickens the regular bitmap by one pixel inside the cell.
typedef struct {
    int w;
    int h;
    int ascent;
    int row_bytes;
    const uint8_t *regular;
    const uint8_t *bold;
    const glyph_range_t *ranges;
    int range_count;
} font_face_t;

// 1 is 6x13. 2..4 are Spleen 12x24, 16x32 and 32x64.
const font_face_t *font_face(int index);
const uint8_t *font_face_glyph(const font_face_t *face, uint16_t cp, bool bold);

// 8-byte bitmap for the status strip; non-ASCII returns a blank.
const uint8_t *font_status_glyph(char c);
