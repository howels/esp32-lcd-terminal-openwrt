// glyph.c — range-table lookup over the generated font data.
#include "font_spleen.h"
#include "glyph.h"
#include "render.h"

// Terminal rows are overwhelmingly one script at a time, so remembering the
// last range that matched turns the scan into a single comparison in practice.
static uint16_t s_cache;

const uint8_t *font_glyph(uint16_t cp, bool bold)
{
    const uint8_t *table = bold ? font6x13_bold : font6x13_regular;

    const glyph_range_t *r = &font6x13_ranges[s_cache];
    if (cp >= r->lo && cp <= r->hi) {
        return &table[(r->base + cp - r->lo) * FONT_CELL_H];
    }

    for (unsigned i = 0; i < FONT6X13_RANGE_COUNT; i++) {
        r = &font6x13_ranges[i];
        if (cp < r->lo) break;                  // ranges are ascending
        if (cp <= r->hi) {
            s_cache = (uint16_t)i;
            return &table[(r->base + cp - r->lo) * FONT_CELL_H];
        }
    }
    return &table[0];                           // the unmapped-codepoint box
}

static const font_face_t k_faces[FONT_FACE_COUNT] = {
    { FONT_CELL_W, FONT_CELL_H, 11, 1,
      font6x13_regular, font6x13_bold, font6x13_ranges, FONT6X13_RANGE_COUNT },
    { SPLEEN12X24_W, SPLEEN12X24_H, SPLEEN12X24_ASCENT, SPLEEN12X24_ROW_BYTES,
      spleen12x24_bits, NULL, spleen12x24_ranges, SPLEEN12X24_RANGES },
    { SPLEEN16X32_W, SPLEEN16X32_H, SPLEEN16X32_ASCENT, SPLEEN16X32_ROW_BYTES,
      spleen16x32_bits, NULL, spleen16x32_ranges, SPLEEN16X32_RANGES },
    { SPLEEN32X64_W, SPLEEN32X64_H, SPLEEN32X64_ASCENT, SPLEEN32X64_ROW_BYTES,
      spleen32x64_bits, NULL, spleen32x64_ranges, SPLEEN32X64_RANGES },
};

const font_face_t *font_face(int index)
{
    if (index < 1) index = 1;
    if (index > FONT_FACE_COUNT) index = FONT_FACE_COUNT;
    return &k_faces[index - 1];
}

const uint8_t *font_face_glyph(const font_face_t *face, uint16_t cp, bool bold)
{
    const uint8_t *table = (bold && face->bold != NULL) ? face->bold : face->regular;
    int stride = face->row_bytes * face->h;
    for (int i = 0; i < face->range_count; i++) {
        const glyph_range_t *r = &face->ranges[i];
        if (cp < r->lo) break;
        if (cp <= r->hi) return &table[(r->base + (int)cp - r->lo) * stride];
    }
    return table;
}

const uint8_t *font_status_glyph(char c)
{
    if (c < STATUS_FONT_FIRST || c > STATUS_FONT_LAST) c = ' ';
    return &font5x8_ascii[(c - STATUS_FONT_FIRST) * STATUS_FONT_H];
}
