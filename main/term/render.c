// render.c — shadow-diffing rasteriser for the terminal grid.
//
// Per frame, per visible row:
//   snapshot the model row -> diff against the shadow -> find changed column
//   runs -> rasterise each run into a strip -> copy into the framebuffer.
//
// Colours everywhere are byte-swapped RGB565; see the byte-order note in lcd.h.
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "board_pins.h"
#include "font_spleen.h"
#include "lcd.h"
#include "render.h"
#include "term.h"
#include "glyph.h"

static const char *TAG = "render";

#define STRIP_PIXELS   (GRID_W * SPLEEN32X64_H)
#define STRIP_BYTES    (STRIP_PIXELS * sizeof(uint16_t))

// Rows physically on the glass. Sentinel-stamped by render_invalidate_*.
static term_cell_t s_shadow[TERM_ROWS][TERM_COLS];
static term_cell_t s_scratch[TERM_COLS];

// One row strip. On the S3, lcd_raw_push copies it into the framebuffer
// before returning. On the ESP32-32E the SPI DMA reads it directly, so the
// allocation has to be byte-addressable DRAM. MALLOC_CAP_INTERNAL alone can
// return the ESP32's instruction RAM, and a 16-bit store there is a fault.
static uint16_t *s_strip;

static int  s_face = 1;
static bool s_kbd_visible;
static int  s_view_top, s_view_left;
static int  s_last_view_top = -1, s_last_view_left = -1, s_last_face = -1;
static bool s_last_kbd = false;

static bool s_need_letterbox = true;   // repaint the sliver below the last row
// Set by the render_invalidate_* calls. Without it the fast-path gate in
// render_frame() — which only looks at the model generation and the cursor —
// would return before ever consulting the shadow, and any repaint requested by
// something other than the terminal itself (a dismissed overlay, say) would be
// silently dropped.
static bool s_forced_dirty = true;
static int  s_prev_cx = -1, s_prev_cy = -1;
static bool s_prev_cursor_on;
static bool s_last_reverse_video;

static uint32_t s_last_generation;
static int64_t  s_blink_epoch_us;
static uint32_t s_seen_generation;

#define BLINK_PERIOD_US 530000

// --- Colour helpers ---------------------------------------------------------

// Halve each channel of a byte-swapped RGB565. Cached because DIM runs are
// almost always long stretches of one colour.
static uint16_t dim_color(uint16_t swapped)
{
    static uint16_t last_in, last_out;
    if (swapped == last_in && last_out) return last_out;
    uint16_t v = (uint16_t)((swapped >> 8) | (swapped << 8));
    uint16_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
    v = (uint16_t)(((r >> 1) << 11) | ((g >> 1) << 5) | (b >> 1));
    last_in = swapped;
    last_out = (uint16_t)((v >> 8) | (v << 8));
    return last_out;
}

// --- Rasteriser -------------------------------------------------------------

static uint32_t row_mask(const uint8_t *row, int width, bool smear)
{
    uint32_t bits = 0;
    if (row != NULL) {
        for (int x = 0; x < width; x++) {
            if (row[x >> 3] & (uint8_t)(0x80 >> (x & 7))) {
                bits |= 1u << (width - 1 - x);
            }
        }
    }
    // One pixel to the right, clipped to this cell. The font's own side
    // bearing stays, so a bold letter does not run into the next one.
    if (smear) bits |= bits >> 1;
    return bits;
}

static uint32_t full_mask(int width)
{
    if (width >= 32) return 0xffffffffu;
    return (1u << width) - 1u;
}

// Draw cells [c0..c1] of `row` into `dst`, whose stride is `stride` pixels.
// The face is drawn 1:1. There is no integer scale of a smaller bitmap.
static void raster_run(uint16_t *dst, int stride, const term_cell_t *row,
                       int c0, int c1, const font_face_t *face, bool reverse_video,
                       int cursor_col)
{
    const int cw = face->w;
    const int ch = face->h;

    for (int col = c0; col <= c1; col++) {
        const term_cell_t *cell = &row[col];
        uint16_t fg = cell->fg;
        uint16_t bg = cell->bg;
        uint16_t attr = cell->attr;

        if (attr & ATTR_DIM)     fg = dim_color(fg);
        if (attr & ATTR_INVISIBLE) fg = bg;
        bool rev = (attr & ATTR_REVERSE) != 0;
        if (reverse_video) rev = !rev;
        if (col == cursor_col)  rev = !rev;
        if (rev) { uint16_t tmp = fg; fg = bg; bg = tmp; }

        bool want_bold = (attr & (ATTR_BOLD | ATTR_BLINK)) != 0;
        const uint8_t *glyph = NULL;
        if ((attr & ATTR_WIDE_TAIL) == 0) {
            glyph = font_face_glyph(face, cell->ch, want_bold && face->bold != NULL);
        }
        bool smear = want_bold && face->bold == NULL;

        uint16_t *base = dst + (col - c0) * cw;
        for (int gy = 0; gy < ch; gy++) {
            const uint8_t *grow = glyph ? glyph + gy * face->row_bytes : NULL;
            uint32_t bits = row_mask(grow, cw, smear);
            if ((attr & ATTR_UNDERLINE) && gy == face->ascent) bits = full_mask(cw);
            if ((attr & ATTR_STRIKE) && gy == ch / 2) bits = full_mask(cw);
            uint16_t *p = base + gy * stride;
            for (int x = 0; x < cw; x++) {
                p[x] = (bits & (1u << (cw - 1 - x))) ? fg : bg;
            }
        }
    }
}

// --- Viewport ---------------------------------------------------------------

static int visible_rows(void)
{
    int pixels = s_kbd_visible ? KBD_Y : GRID_H;
    const font_face_t *face = font_face(s_face);
    int rows = pixels / face->h;
    return rows > TERM_ROWS ? TERM_ROWS : rows;
}

static int visible_cols(void)
{
    const font_face_t *face = font_face(s_face);
    int cols = GRID_W / face->w;
    return cols > TERM_COLS ? TERM_COLS : cols;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// Keep the cursor on screen. With the keyboard up this is what stops you typing
// blind: the prompt is always parked directly above the keys.
static void update_viewport(int cx, int cy)
{
    int rows = visible_rows();
    int cols = visible_cols();

    if (rows >= TERM_ROWS) {
        s_view_top = 0;
    } else {
        s_view_top = clampi(cy - (rows - 1), 0, TERM_ROWS - rows);
    }
    if (cols >= TERM_COLS) {
        s_view_left = 0;
    } else if (cx < s_view_left) {
        s_view_left = cx;
    } else if (cx >= s_view_left + cols) {
        s_view_left = cx - cols + 1;
    }
    s_view_left = clampi(s_view_left, 0, TERM_COLS - cols);
}

// --- Public -----------------------------------------------------------------

esp_err_t render_init(void)
{
    s_strip = (uint16_t *)heap_caps_malloc(STRIP_BYTES, MALLOC_CAP_DMA);
    if (s_strip == NULL) {
        ESP_LOGE(TAG, "no internal RAM for row strip (%d bytes)", (int)STRIP_BYTES);
        return ESP_ERR_NO_MEM;
    }
    render_invalidate_all();
    s_blink_epoch_us = esp_timer_get_time();
    ESP_LOGI(TAG, "%dx%d grid, %d-byte strip, free internal %u",
             TERM_COLS, TERM_ROWS, (int)STRIP_BYTES,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

void render_invalidate_rows(int r0, int r1)
{
    r0 = clampi(r0, 0, TERM_ROWS - 1);
    r1 = clampi(r1, 0, TERM_ROWS - 1);
    for (int r = r0; r <= r1; r++) {
        for (int c = 0; c < TERM_COLS; c++) {
            s_shadow[r][c].ch = 0xFFFF;
            s_shadow[r][c].attr = 0xFFFF;
        }
    }
    s_forced_dirty = true;
}

void render_invalidate_all(void)
{
    render_invalidate_rows(0, TERM_ROWS - 1);
    s_need_letterbox = true;
}

void render_invalidate_pixel_band(int y0, int y1)
{
    const int ch = font_face(s_face)->h;
    if (y1 < GRID_Y) return;
    if (y0 < GRID_Y) y0 = GRID_Y;

    int first = (y0 - GRID_Y) / ch;
    int last  = (y1 - GRID_Y) / ch;

    for (int i = first; i <= last; i++) {
        int r = s_view_top + i;          // screen row -> model row
        if (r < 0) continue;
        if (r >= TERM_ROWS) break;
        render_invalidate_rows(r, r);
    }
}

void render_set_face(int face)
{
    face = clampi(face, 1, FONT_FACE_COUNT);
    if (face == s_face) return;
    s_face = face;
    render_invalidate_all();
}

int render_get_face(void) { return s_face; }

void render_set_scale(int scale) { render_set_face(scale); }
int render_get_scale(void) { return s_face; }

void render_glyph_size(int *w, int *h)
{
    const font_face_t *face = font_face(s_face);
    *w = face->w;
    *h = face->h;
}

void render_set_keyboard_visible(bool visible)
{
    if (visible == s_kbd_visible) return;
    s_kbd_visible = visible;
    render_invalidate_all();
}

void render_clear_grid(void)
{
    lcd_raw_fill_rect(GRID_X, GRID_Y, GRID_W, GRID_H, lcd_rgb(0, 0, 0));
    render_invalidate_all();
}

bool render_frame(void)
{
    int requested = term_take_glyph_scale();
    if (requested != 0) render_set_scale(requested);

    int cx, cy;
    bool cursor_visible, cursor_blink, reverse_video;
    uint32_t gen = 0;
    term_cursor_state(&cx, &cy, &cursor_visible, &cursor_blink, &reverse_video, &gen);

    // A solid cursor while output is streaming reads as "alive"; a blinking one
    // is just noise. Restart the blink phase whenever the model changed.
    int64_t now = esp_timer_get_time();
    if (gen != s_seen_generation) {
        s_seen_generation = gen;
        s_blink_epoch_us = now;
    }
    bool blink_on = true;
    if (cursor_blink && (now - s_blink_epoch_us) > 200000) {
        blink_on = (((now - s_blink_epoch_us) / BLINK_PERIOD_US) & 1) == 0;
    }
    bool cursor_on = cursor_visible && blink_on;

    update_viewport(cx, cy);

    // A host write bumps the generation and falls through to the cell diff.
    // Scroll rotates row pointers and blanks the lines that entered; the
    // shadow still holds the cells on the glass, so those rows differ and
    // are the ones sent. The S3 flushes its whole frame anyway, because
    // that controller has no row window. The ST7796 sends only these rows.
    if (s_view_top != s_last_view_top || s_view_left != s_last_view_left ||
        s_face != s_last_face || s_kbd_visible != s_last_kbd ||
        reverse_video != s_last_reverse_video) {
        render_invalidate_all();
        s_need_letterbox = true;
        s_last_view_top = s_view_top;
        s_last_view_left = s_view_left;
        s_last_face = s_face;
        s_last_kbd = s_kbd_visible;
        s_last_reverse_video = reverse_video;
    } else if (!s_forced_dirty && gen == s_last_generation &&
               cx == s_prev_cx && cy == s_prev_cy && cursor_on == s_prev_cursor_on) {
        return false;                            // nothing at all to do
    }
    s_last_generation = gen;

    // The cursor is a synthetic reverse-video overlay, so the shadow diff
    // cannot see it move. Stamp the cells it left and the cells it entered.
    if (cx != s_prev_cx || cy != s_prev_cy || cursor_on != s_prev_cursor_on) {
        if (s_prev_cy >= 0 && s_prev_cy < TERM_ROWS && s_prev_cx < TERM_COLS) {
            s_shadow[s_prev_cy][s_prev_cx].ch = 0xFFFF;
        }
        if (cy < TERM_ROWS && cx < TERM_COLS) {
            s_shadow[cy][cx].ch = 0xFFFF;
        }
        s_prev_cx = cx;
        s_prev_cy = cy;
        s_prev_cursor_on = cursor_on;
    }

    const int rows = visible_rows();
    const int cols = visible_cols();
    const font_face_t *face = font_face(s_face);
    const int cw = face->w;
    const int chh = face->h;

    bool painted = false;
    s_forced_dirty = false;      // the shadow diff below now owns the repaint
    lcd_raw_start();

    for (int i = 0; i < rows; i++) {
        int r = s_view_top + i;
        if (r >= TERM_ROWS) break;

        term_snapshot_row(r, s_scratch);

        // Find the changed column runs within the visible window.
        int first = -1, last = -1, runs = 0, changed = 0;
        bool in_run = false;
        for (int j = 0; j < cols; j++) {
            int c = s_view_left + j;
            bool diff = memcmp(&s_scratch[c], &s_shadow[r][c], sizeof(term_cell_t)) != 0;
            if (diff) {
                changed++;
                if (first < 0) first = c;
                last = c;
                if (!in_run) { runs++; in_run = true; }
            } else {
                in_run = false;
            }
        }
        if (changed == 0) continue;

        // Every setAddrWindow costs ~10-20us, so more than a couple of runs is
        // more expensive than just repainting the row.
        int c0 = first, c1 = last;
        if (runs > 2 || changed * 2 > cols) {
            c0 = s_view_left;
            c1 = s_view_left + cols - 1;
        }

        int span = c1 - c0 + 1;
        int stride = span * cw;
        uint16_t *strip = s_strip;

        int cursor_col = (cursor_on && r == cy) ? cx : -1;
        raster_run(strip, stride, s_scratch, c0, c1, face, reverse_video, cursor_col);

        lcd_raw_push_dma(strip,
                         GRID_X + (c0 - s_view_left) * cw,
                         GRID_Y + i * chh,
                         stride, chh);

        memcpy(&s_shadow[r][c0], &s_scratch[c0], span * sizeof(term_cell_t));
        painted = true;
    }

    // Slivers the face does not cover. 16x32 leaves 24 pixels under the grid,
    // 32x64 leaves 56. Only on layout changes.
    if (s_need_letterbox) {
        int used_h = rows * chh;
        int limit = s_kbd_visible ? KBD_Y : GRID_H;
        if (used_h < limit) {
            lcd_raw_fill_rect(GRID_X, GRID_Y + used_h, GRID_W, limit - used_h,
                              lcd_rgb(0, 0, 0));
        }
        int used_w = cols * cw;
        if (used_w < GRID_W) {
            lcd_raw_fill_rect(GRID_X + used_w, GRID_Y, GRID_W - used_w, limit,
                              lcd_rgb(0, 0, 0));
        }
        s_need_letterbox = false;
        painted = true;
    }

    lcd_raw_end();
    return painted;
}
