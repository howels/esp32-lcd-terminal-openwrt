// lcd.cpp — AXS15231B on the JC4832W535 QSPI bus, plus its I2C touch controller.
//
// The QSPI draw path sets the column window and then writes pixels from the
// top of the frame (RAMWR) or as a continuation (RAMWRC). It does not program
// a row window. Partial rectangles therefore go into a portrait framebuffer
// and the whole frame is sent when the caller closes a batch.
//
// Landscape point (lx, ly), 480 by 320, maps to native (nx, ny), 320 by 480:
//   nx = 319 - ly
//   ny = lx
// That is a 90 degree clockwise rotation of the portrait panel.

#include "lcd.h"
#include "board_pins.h"

#include <cstring>

extern "C" {
#include "glyph.h"
}

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "lcd";

static const char *s_touch_name = "none";
static uint8_t s_touch_addr = 0;
static uint8_t s_touch_offset = 0;

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_touch_handle_t s_touch;
static uint16_t *s_fb;
static int s_batch;
static bool s_dirty;
static int s_bl_percent;
static SemaphoreHandle_t s_flush_done;

static bool IRAM_ATTR on_color_done(esp_lcd_panel_io_handle_t io,
                                    esp_lcd_panel_io_event_data_t *edata,
                                    void *ctx)
{
    (void)io;
    (void)edata;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &woken);
    return woken == pdTRUE;
}

static void fb_put(int lx, int ly, uint16_t color)
{
    if ((unsigned)lx >= LCD_W || (unsigned)ly >= LCD_H) return;
    int nx = LCD_H_RES_NATIVE - 1 - ly;
    int ny = lx;
    s_fb[ny * LCD_H_RES_NATIVE + nx] = color;
}

static void blit(const uint16_t *buf, int x, int y, int w, int h, uint16_t solid, bool use_solid)
{
    if (w <= 0 || h <= 0 || s_fb == NULL) return;
    // A landscape row is one column of the native buffer (nx is constant,
    // ny runs with lx). Writes are scattered through PSRAM; the panel gives
    // no row address, so the framebuffer stays in native order.
    for (int row = 0; row < h; row++) {
        int ly = y + row;
        if ((unsigned)ly >= LCD_H) continue;
        int nx = LCD_H_RES_NATIVE - 1 - ly;
        for (int col = 0; col < w; col++) {
            int lx = x + col;
            if ((unsigned)lx >= LCD_W) continue;
            uint16_t color = use_solid ? solid : buf[row * w + col];
            s_fb[(size_t)lx * LCD_H_RES_NATIVE + nx] = color;
        }
    }
    s_dirty = true;
}

// 32 native rows is 20480 bytes. The ESP32-S3 SPI DMA limit is 32768, and a
// transaction over that limit is split with no RAMWRC between the pieces.
static const int k_band_rows = 32;

// The panel has no row address, so every update sends the whole 320x480 frame.
// A failed band leaves s_dirty set and the next display tick tries again.
static void flush_fb(void)
{
    if (!s_dirty || s_panel == NULL || s_fb == NULL) return;

    while (xSemaphoreTake(s_flush_done, 0) == pdTRUE) {
    }

    const int width = LCD_H_RES_NATIVE;
    const int rows = LCD_V_RES_NATIVE;
    for (int y = 0; y < rows; y += k_band_rows) {
        int h = k_band_rows;
        if (y + h > rows) h = rows - y;
        const uint16_t *band = s_fb + (size_t)y * width;
        esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, y, width, y + h, band);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "flush y=%d: %s", y, esp_err_to_name(err));
            return;
        }
        if (xSemaphoreTake(s_flush_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
            ESP_LOGW(TAG, "panel transfer timed out at y=%d", y);
            return;
        }
    }
    s_dirty = false;
}

static void maybe_flush(void)
{
    if (s_batch == 0) flush_fb();
}

extern "C" void lcd_flush_pending(void)
{
    if (s_batch == 0) flush_fb();
}

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer = {};
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.duty_resolution = LEDC_TIMER_10_BIT;
    timer.timer_num = LEDC_TIMER_1;
    timer.freq_hz = 5000;
    timer.clk_cfg = LEDC_AUTO_CLK;

    ledc_channel_config_t channel = {};
    channel.gpio_num = LCD_PIN_BL;
    channel.speed_mode = LEDC_LOW_SPEED_MODE;
    channel.channel = LEDC_CHANNEL_1;
    channel.timer_sel = LEDC_TIMER_1;
    channel.duty = 0;
    channel.hpoint = 0;

    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) return err;
    return ledc_channel_config(&channel);
}

static void touch_try_init(void)
{
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = I2C_PORT_NUM;
    bus_cfg.sda_io_num = (gpio_num_t)I2C_PIN_SDA;
    bus_cfg.scl_io_num = (gpio_num_t)I2C_PIN_SCL;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus = NULL;
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch I2C bus: %s", esp_err_to_name(err));
        return;
    }

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_i2c_config_t io_cfg = {};
    io_cfg.dev_addr = TOUCH_ADDR_AXS15231B;
    io_cfg.scl_speed_hz = I2C_FREQ_HZ;
    io_cfg.control_phase_bytes = 1;
    io_cfg.dc_bit_offset = 0;
    io_cfg.lcd_cmd_bits = 8;
    io_cfg.lcd_param_bits = 8;
    io_cfg.flags.disable_control_phase = 1;
    err = esp_lcd_new_panel_io_i2c(bus, &io_cfg, &io);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch IO: %s", esp_err_to_name(err));
        i2c_del_master_bus(bus);
        return;
    }

    esp_lcd_touch_config_t tp_cfg = {};
    tp_cfg.x_max = LCD_H_RES_NATIVE;
    tp_cfg.y_max = LCD_V_RES_NATIVE;
    tp_cfg.rst_gpio_num = GPIO_NUM_NC;
    tp_cfg.int_gpio_num = GPIO_NUM_NC;
    err = esp_lcd_touch_new_i2c_axs15231b(io, &tp_cfg, &s_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch init: %s", esp_err_to_name(err));
        s_touch = NULL;
        esp_lcd_panel_io_del(io);
        i2c_del_master_bus(bus);
        return;
    }
    s_touch_name = "AXS15231B";
    s_touch_addr = TOUCH_ADDR_AXS15231B;
}

extern "C" {

esp_err_t lcd_init(void)
{
    s_flush_done = xSemaphoreCreateBinary();
    if (s_flush_done == NULL) return ESP_ERR_NO_MEM;

    size_t fb_bytes = (size_t)LCD_H_RES_NATIVE * LCD_V_RES_NATIVE * sizeof(uint16_t);
    s_fb = (uint16_t *)heap_caps_aligned_alloc(64, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_fb == NULL) {
        ESP_LOGE(TAG, "framebuffer alloc failed (%u bytes)", (unsigned)fb_bytes);
        return ESP_ERR_NO_MEM;
    }
    memset(s_fb, 0, fb_bytes);

    spi_bus_config_t buscfg = {};
    buscfg.data0_io_num = LCD_PIN_D0;
    buscfg.data1_io_num = LCD_PIN_D1;
    buscfg.sclk_io_num = LCD_PIN_CLK;
    buscfg.data2_io_num = LCD_PIN_D2;
    buscfg.data3_io_num = LCD_PIN_D3;
    buscfg.data4_io_num = -1;
    buscfg.data5_io_num = -1;
    buscfg.data6_io_num = -1;
    buscfg.data7_io_num = -1;
    buscfg.max_transfer_sz = (int)fb_bytes;
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {};
    io_cfg.cs_gpio_num = (gpio_num_t)LCD_PIN_CS;
    io_cfg.dc_gpio_num = GPIO_NUM_NC;
    io_cfg.spi_mode = 3;
    io_cfg.pclk_hz = 40 * 1000 * 1000;
    io_cfg.trans_queue_depth = 4;
    io_cfg.on_color_trans_done = on_color_done;
    io_cfg.user_ctx = s_flush_done;
    io_cfg.lcd_cmd_bits = 32;
    io_cfg.lcd_param_bits = 8;
    io_cfg.cs_ena_posttrans = 3;
    io_cfg.flags.quad_mode = 1;
    io_cfg.flags.psram_dma_direct = 1;
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel io: %s", esp_err_to_name(err));
        return err;
    }

    axs15231b_vendor_config_t vendor = {};
    vendor.flags.use_qspi_interface = 1;
    esp_lcd_panel_dev_config_t panel_cfg = {};
    panel_cfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_cfg.bits_per_pixel = 16;
    panel_cfg.reset_gpio_num = GPIO_NUM_NC;
    panel_cfg.vendor_config = &vendor;
    err = esp_lcd_new_panel_axs15231b(io, &panel_cfg, &s_panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_lcd_panel_reset(s_panel);
    if (err != ESP_OK) return err;
    err = esp_lcd_panel_init(s_panel);
    if (err != ESP_OK) return err;
    err = esp_lcd_panel_disp_on_off(s_panel, true);
    if (err != ESP_OK) return err;

    err = backlight_init();
    if (err != ESP_OK) return err;
    touch_try_init();

    s_dirty = true;
    flush_fb();
    ESP_LOGI(TAG, "AXS15231B %dx%d landscape, touch: %s @ 0x%02X",
             LCD_W, LCD_H, s_touch_name, s_touch_addr);
    return ESP_OK;
}

int lcd_width(void)  { return LCD_W; }
int lcd_height(void) { return LCD_H; }

void lcd_backlight_set(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    s_bl_percent = percent;
    uint32_t duty = (1023U * (uint32_t)percent) / 100U;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

int lcd_backlight_get(void) { return s_bl_percent; }

static void map_touch(uint16_t tx, uint16_t ty, uint16_t *lx, uint16_t *ly)
{
    int x = (int)ty;
    int y = LCD_H_RES_NATIVE - 1 - (int)tx;
    if (s_touch_offset & 2) x = LCD_W - 1 - x;
    if (s_touch_offset & 4) y = LCD_H - 1 - y;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= LCD_W) x = LCD_W - 1;
    if (y >= LCD_H) y = LCD_H - 1;
    *lx = (uint16_t)x;
    *ly = (uint16_t)y;
}

bool lcd_get_touch(uint16_t *x, uint16_t *y)
{
    uint16_t rx, ry;
    if (!lcd_get_touch_raw(&rx, &ry)) return false;
    map_touch(rx, ry, x, y);
    return true;
}

bool lcd_get_touch_raw(uint16_t *x, uint16_t *y)
{
    if (s_touch == NULL) return false;
    if (esp_lcd_touch_read_data(s_touch) != ESP_OK) return false;
    uint8_t n = 0;
    uint16_t tx = 0, ty = 0;
    if (!esp_lcd_touch_get_coordinates(s_touch, &tx, &ty, NULL, &n, 1) || n == 0) {
        return false;
    }
    *x = tx;
    *y = ty;
    return true;
}

const char *lcd_touch_name(void) { return s_touch_name; }
uint8_t lcd_touch_addr(void) { return s_touch_addr; }

void lcd_touch_set_offset_rotation(uint8_t offset) { s_touch_offset = (uint8_t)(offset & 6); }
uint8_t lcd_touch_get_offset_rotation(void) { return s_touch_offset; }

void lcd_raw_fill(uint16_t color)
{
    if (s_fb == NULL) return;
    for (size_t i = 0; i < (size_t)LCD_H_RES_NATIVE * LCD_V_RES_NATIVE; i++) s_fb[i] = color;
    s_dirty = true;
    maybe_flush();
}

void lcd_raw_start(void) { s_batch++; }
void lcd_raw_end(void)
{
    if (s_batch > 0) s_batch--;
    if (s_batch == 0) flush_fb();
}

void lcd_raw_push(const uint16_t *buf, int x, int y, int w, int h)
{
    blit(buf, x, y, w, h, 0, false);
    maybe_flush();
}

void lcd_raw_push_dma(const uint16_t *buf, int x, int y, int w, int h)
{
    // The name is historical. Both pushes copy into the framebuffer before
    // they return; the QSPI DMA reads that framebuffer, not the caller's buffer.
    lcd_raw_push(buf, x, y, w, h);
}

void lcd_raw_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    blit(NULL, x, y, w, h, color, true);
    maybe_flush();
}

static int text_width_px(const char *s, int scale)
{
    return (int)strlen(s) * CELL_W * scale;
}

static void paint_text(int x, int y, const char *s, int scale, uint16_t fg)
{
    const int cw = CELL_W * scale;
    for (int i = 0; s[i] != '\0'; i++) {
        const uint8_t *g = font_glyph((uint8_t)s[i], false);
        int ox = x + i * cw;
        for (int gy = 0; gy < CELL_H; gy++) {
            uint8_t bits = g[gy];
            for (int gx = 0; gx < CELL_W; gx++) {
                if ((bits & (0x80 >> gx)) == 0) continue;
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        fb_put(ox + gx * scale + sx, y + gy * scale + sy, fg);
                    }
                }
            }
        }
    }
}

void lcd_paint_host_gone(void)
{
    if (s_fb == NULL) return;
    uint16_t bg = lcd_rgb(0x9A, 0x14, 0x14);
    uint16_t fg = lcd_rgb(0xFF, 0xFF, 0xFF);
    size_t n = (size_t)LCD_H_RES_NATIVE * LCD_V_RES_NATIVE;
    for (size_t i = 0; i < n; i++) s_fb[i] = bg;

    const char *line1 = "HOST GONE";
    const char *line2 = "USB host is offline";
    int scale1 = 4;
    int scale2 = 2;
    int w1 = text_width_px(line1, scale1);
    int w2 = text_width_px(line2, scale2);
    paint_text((LCD_W - w1) / 2, 96, line1, scale1, fg);
    paint_text((LCD_W - w2) / 2, 168, line2, scale2, fg);

    for (int i = 0; i < 6; i++) {
        for (int x = 0; x < LCD_W; x++) {
            fb_put(x, i, fg);
            fb_put(x, LCD_H - 1 - i, fg);
        }
        for (int y = 0; y < LCD_H; y++) {
            fb_put(i, y, fg);
            fb_put(LCD_W - 1 - i, y, fg);
        }
    }

    s_dirty = true;
    flush_fb();
}

} // extern "C"
