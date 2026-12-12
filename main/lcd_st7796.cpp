// lcd_st7796.cpp — ST7796 on the LCDWiki E32R35T, plus its XPT2046 touch.
//
// The panel is 320x480 portrait. swap_xy sets MADCTL MV so the controller's
// X axis is the landscape 480 and its Y axis is the 320. Rectangles from the
// terminal are already landscape, so they go to the glass without a
// framebuffer. The module has no PSRAM, and a 320x480 RGB565 frame is 300 KB.
//
// The XPT2046 shares SPI2 with the panel (SCLK 14, MOSI 13, MISO 12) and
// has its own chip select. Only the disp task calls this file.

#include "lcd.h"
#include "board_pins.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7796.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "lcd";

static esp_lcd_panel_handle_t s_panel;
static spi_device_handle_t s_touch;
static SemaphoreHandle_t s_spi_done;
static int s_bl_percent;
static uint8_t s_touch_offset;

// tx_color queues the SPI DMA and returns. This runs from the SPI ISR when
// the last chunk of that transfer has left the buffer.
static bool IRAM_ATTR spi_color_done(esp_lcd_panel_io_handle_t io,
                                      esp_lcd_panel_io_event_data_t *edata,
                                      void *user_ctx)
{
    (void)io;
    (void)edata;
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)user_ctx, &wake);
    return wake == pdTRUE;
}

// One landscape band. Fills are sliced into this so a full-screen clear does
// not need a 300 KB buffer. 16 rows at 480 wide is 15360 bytes.
static const int k_band_rows = 16;
static uint16_t s_band[LCD_W * k_band_rows] __attribute__((aligned(4)));

static esp_err_t draw_rect(int x, int y, int w, int h, const uint16_t *buf)
{
    if (w <= 0 || h <= 0 || s_panel == NULL) return ESP_OK;
    // A transfer that timed out can still complete and give the semaphore.
    // Drop that give, or the next wait would return before this DMA finishes.
    while (xSemaphoreTake(s_spi_done, 0) == pdTRUE) {
    }
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, x, y, x + w, y + h, buf);
    if (err != ESP_OK) return err;
    // The bitmap is still being clocked out. The caller reuses this buffer
    // for the next row, so wait until the DMA has finished with it. A missed
    // callback must not wedge the display task; the S3 flush uses this same
    // one-second bound.
    if (xSemaphoreTake(s_spi_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGE(TAG, "SPI transfer timed out at %d,%d %dx%d", x, y, w, h);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static void fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    for (int row = 0; row < h;) {
        int bh = h - row;
        if (bh > k_band_rows) bh = k_band_rows;
        int n = w * bh;
        for (int i = 0; i < n; i++) s_band[i] = color;
        esp_err_t err = draw_rect(x, y + row, w, bh, s_band);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "fill %d,%d %dx%d: %s", x, y + row, w, bh, esp_err_to_name(err));
            return;
        }
        row += bh;
    }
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

// XPT2046 control byte: start, channel, 12-bit differential, power down.
// 0xD0 is X, 0x90 is Y, 0xB0 is Z1.
static uint16_t xpt_sample(uint8_t cmd)
{
    uint8_t tx[3] = { cmd, 0, 0 };
    uint8_t rx[3] = { 0, 0, 0 };
    spi_transaction_t t = {};
    t.length = 24;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    if (spi_device_polling_transmit(s_touch, &t) != ESP_OK) return 0;
    return (uint16_t)((((uint16_t)rx[1] << 8) | rx[2]) >> 3);
}

static uint16_t xpt_median(uint8_t cmd)
{
    uint16_t a = xpt_sample(cmd);
    uint16_t b = xpt_sample(cmd);
    uint16_t c = xpt_sample(cmd);
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) { uint16_t t = b; b = c; c = t; }
    if (a > b) { uint16_t t = a; a = b; b = t; }
    return b;
}

static int scale_axis(int v, int vmin, int vmax, int out)
{
    if (v < vmin) v = vmin;
    if (v > vmax) v = vmax;
    return (v - vmin) * (out - 1) / (vmax - vmin);
}

extern "C" {

esp_err_t lcd_init(void)
{
    spi_bus_config_t buscfg = {};
    buscfg.mosi_io_num = LCD_PIN_MOSI;
    buscfg.miso_io_num = LCD_PIN_MISO;
    buscfg.sclk_io_num = LCD_PIN_CLK;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    buscfg.max_transfer_sz = LCD_W * 64 * (int)sizeof(uint16_t);
    s_spi_done = xSemaphoreCreateBinary();
    if (s_spi_done == NULL) return ESP_ERR_NO_MEM;

    esp_err_t err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {};
    io_cfg.cs_gpio_num = (gpio_num_t)LCD_PIN_CS;
    io_cfg.dc_gpio_num = (gpio_num_t)LCD_PIN_DC;
    io_cfg.spi_mode = 0;
    io_cfg.pclk_hz = 40 * 1000 * 1000;
    io_cfg.trans_queue_depth = 4;
    io_cfg.on_color_trans_done = spi_color_done;
    io_cfg.user_ctx = s_spi_done;
    io_cfg.lcd_cmd_bits = 8;
    io_cfg.lcd_param_bits = 8;
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel io: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_dev_config_t panel_cfg = {};
    panel_cfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_cfg.bits_per_pixel = 16;
    // RST is the ESP32 EN pin. Leave it unconnected here.
    panel_cfg.reset_gpio_num = GPIO_NUM_NC;
    err = esp_lcd_new_panel_st7796(io, &panel_cfg, &s_panel);
    if (err != ESP_OK) return err;
    err = esp_lcd_panel_reset(s_panel);
    if (err != ESP_OK) return err;
    err = esp_lcd_panel_init(s_panel);
    if (err != ESP_OK) return err;
    // LCDWiki direction 1: MV set, so X is 480 and Y is 320.
    err = esp_lcd_panel_swap_xy(s_panel, true);
    if (err != ESP_OK) return err;
    err = esp_lcd_panel_disp_on_off(s_panel, true);
    if (err != ESP_OK) return err;

    spi_device_interface_config_t touch_cfg = {};
    touch_cfg.clock_speed_hz = 2 * 1000 * 1000;
    touch_cfg.mode = 0;
    touch_cfg.spics_io_num = TOUCH_PIN_CS;
    touch_cfg.queue_size = 1;
    err = spi_bus_add_device(SPI2_HOST, &touch_cfg, &s_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch SPI: %s", esp_err_to_name(err));
        s_touch = NULL;
    } else {
        gpio_config_t irq = {};
        irq.pin_bit_mask = 1ULL << TOUCH_PIN_IRQ;
        irq.mode = GPIO_MODE_INPUT;
        gpio_config(&irq);
    }

    err = backlight_init();
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "ST7796 %dx%d landscape, touch: %s",
             LCD_W, LCD_H, s_touch ? "XPT2046" : "none");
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

bool lcd_get_touch_raw(uint16_t *x, uint16_t *y)
{
    if (s_touch == NULL) return false;
    // PENIRQ is active low. A high line is not pressed, so the nine SPI
    // samples below are skipped. A floating read that looks low still has
    // to pass the Z1 test.
    if (gpio_get_level((gpio_num_t)TOUCH_PIN_IRQ) != 0) return false;
    // Z1 rises when the sheet is pressed. Below this the samples are noise.
    if (xpt_median(0xB0) < 300) return false;
    uint16_t rx = xpt_median(0xD0);
    uint16_t ry = xpt_median(0x90);
    if (rx < 100 || ry < 100 || rx > 4000 || ry > 4000) return false;
    *x = rx;
    *y = ry;
    return true;
}

bool lcd_get_touch(uint16_t *x, uint16_t *y)
{
    uint16_t rx, ry;
    if (!lcd_get_touch_raw(&rx, &ry)) return false;
    // MADCTL MV maps the panel's long axis onto landscape X, and that axis
    // runs right to left, so the scaled sample is mirrored. Raw Y is the
    // long axis. The crosshair mode mirrors either result again with
    // offset bits 2 and 4.
    int lx = LCD_W - 1 - scale_axis(ry, TOUCH_Y_MIN, TOUCH_Y_MAX, LCD_W);
    int ly = LCD_H - 1 - scale_axis(rx, TOUCH_X_MIN, TOUCH_X_MAX, LCD_H);
    if (s_touch_offset & 2) lx = LCD_W - 1 - lx;
    if (s_touch_offset & 4) ly = LCD_H - 1 - ly;
    *x = (uint16_t)lx;
    *y = (uint16_t)ly;
    return true;
}

const char *lcd_touch_name(void) { return s_touch ? "XPT2046" : "none"; }
uint8_t lcd_touch_addr(void) { return 0; }

void lcd_touch_set_offset_rotation(uint8_t offset) { s_touch_offset = (uint8_t)(offset & 6); }
uint8_t lcd_touch_get_offset_rotation(void) { return s_touch_offset; }

void lcd_raw_fill(uint16_t color)
{
    fill_rect(0, 0, LCD_W, LCD_H, color);
}

void lcd_raw_start(void) {}
void lcd_raw_end(void) {}

void lcd_raw_push(const uint16_t *buf, int x, int y, int w, int h)
{
    if (buf == NULL) return;
    esp_err_t err = draw_rect(x, y, w, h, buf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "push %d,%d %dx%d: %s", x, y, w, h, esp_err_to_name(err));
    }
}

void lcd_raw_push_dma(const uint16_t *buf, int x, int y, int w, int h)
{
    // draw_rect waits for the DMA, so the caller may reuse the buffer.
    lcd_raw_push(buf, x, y, w, h);
}

void lcd_raw_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    fill_rect(x, y, w, h, color);
}

void lcd_flush_pending(void) {}

void lcd_paint_host_gone(void)
{
    // This module is bus-powered. Unplugging the host removes power, so
    // the full-screen warning the S3 paints here is never on the glass.
}

} // extern "C"
