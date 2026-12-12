// ST7796 4-line SPI panel. The command table is the LCDWiki sequence for the
// 3.5 inch 320x480 glass (command-set unlock, power, gamma, then lock).
// MADCTL comes from the panel config: BGR from rgb_ele_order. swap_xy and
// mirror update that register afterwards. Pixel bytes are sent in memory
// order; this firmware's lcd_rgb565() already stores the high byte first.

#include <stdlib.h>
#include <string.h>
#include <sys/cdefs.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_st7796.h"

static const char *TAG = "lcd_panel.st7796";

typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_panel_io_handle_t io;
    gpio_num_t reset_gpio_num;
    bool reset_level;
    int x_gap;
    int y_gap;
    uint8_t madctl_val;
    uint8_t colmod_val;
} st7796_panel_t;

static esp_err_t tx(st7796_panel_t *panel, int cmd, const void *data, size_t len)
{
    return esp_lcd_panel_io_tx_param(panel->io, cmd, data, len);
}

static esp_err_t panel_del(esp_lcd_panel_t *panel)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    if (st->reset_gpio_num >= 0) gpio_reset_pin(st->reset_gpio_num);
    free(st);
    return ESP_OK;
}

static esp_err_t panel_reset(esp_lcd_panel_t *panel)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    if (st->reset_gpio_num >= 0) {
        gpio_set_level(st->reset_gpio_num, st->reset_level);
        vTaskDelay(pdMS_TO_TICKS(20));
        gpio_set_level(st->reset_gpio_num, !st->reset_level);
        vTaskDelay(pdMS_TO_TICKS(120));
        return ESP_OK;
    }
    // The E32R35T ties the panel reset to the ESP32 EN pin. A GPIO reset
    // would reboot the chip, so this path is a software reset.
    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_SWRESET, NULL, 0), TAG, "SWRESET");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

static esp_err_t panel_init(esp_lcd_panel_t *panel)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);

    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_SLPOUT, NULL, 0), TAG, "SLPOUT");
    vTaskDelay(pdMS_TO_TICKS(120));

    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_COLMOD, (uint8_t[]) { st->colmod_val }, 1), TAG, "COLMOD");

    // Command-set unlock, then the LCDWiki power and gamma table.
    ESP_RETURN_ON_ERROR(tx(st, 0xF0, (uint8_t[]) { 0xC3 }, 1), TAG, "F0");
    ESP_RETURN_ON_ERROR(tx(st, 0xF0, (uint8_t[]) { 0x96 }, 1), TAG, "F0");
    ESP_RETURN_ON_ERROR(tx(st, 0xB4, (uint8_t[]) { 0x01 }, 1), TAG, "B4");
    ESP_RETURN_ON_ERROR(tx(st, 0xB7, (uint8_t[]) { 0xC6 }, 1), TAG, "B7");
    ESP_RETURN_ON_ERROR(tx(st, 0xC0, (uint8_t[]) { 0x80, 0x45 }, 2), TAG, "C0");
    ESP_RETURN_ON_ERROR(tx(st, 0xC1, (uint8_t[]) { 0x13 }, 1), TAG, "C1");
    ESP_RETURN_ON_ERROR(tx(st, 0xC2, (uint8_t[]) { 0xA7 }, 1), TAG, "C2");
    ESP_RETURN_ON_ERROR(tx(st, 0xC5, (uint8_t[]) { 0x20 }, 1), TAG, "C5");
    ESP_RETURN_ON_ERROR(tx(st, 0xE8, (uint8_t[]) {
        0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33
    }, 8), TAG, "E8");
    ESP_RETURN_ON_ERROR(tx(st, 0xE0, (uint8_t[]) {
        0xD0, 0x08, 0x0F, 0x06, 0x06, 0x33, 0x30, 0x33, 0x47, 0x17, 0x13, 0x13, 0x2B, 0x31
    }, 14), TAG, "E0");
    ESP_RETURN_ON_ERROR(tx(st, 0xE1, (uint8_t[]) {
        0xD0, 0x0A, 0x11, 0x0B, 0x09, 0x07, 0x2F, 0x33, 0x47, 0x38, 0x15, 0x16, 0x2C, 0x32
    }, 14), TAG, "E1");
    ESP_RETURN_ON_ERROR(tx(st, 0xF0, (uint8_t[]) { 0x3C }, 1), TAG, "F0");
    ESP_RETURN_ON_ERROR(tx(st, 0xF0, (uint8_t[]) { 0x69 }, 1), TAG, "F0");

    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_MADCTL, (uint8_t[]) { st->madctl_val }, 1), TAG, "MADCTL");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_DISPON, NULL, 0), TAG, "DISPON");
    return ESP_OK;
}

static esp_err_t panel_draw(esp_lcd_panel_t *panel, int x_start, int y_start,
                            int x_end, int y_end, const void *color_data)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    x_start += st->x_gap;
    x_end += st->x_gap;
    y_start += st->y_gap;
    y_end += st->y_gap;

    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_CASET, (uint8_t[]) {
        (x_start >> 8) & 0xFF, x_start & 0xFF,
        ((x_end - 1) >> 8) & 0xFF, (x_end - 1) & 0xFF,
    }, 4), TAG, "CASET");
    ESP_RETURN_ON_ERROR(tx(st, LCD_CMD_RASET, (uint8_t[]) {
        (y_start >> 8) & 0xFF, y_start & 0xFF,
        ((y_end - 1) >> 8) & 0xFF, (y_end - 1) & 0xFF,
    }, 4), TAG, "RASET");
    size_t len = (size_t)(x_end - x_start) * (size_t)(y_end - y_start) * 2;
    return esp_lcd_panel_io_tx_color(st->io, LCD_CMD_RAMWR, color_data, len);
}

static esp_err_t panel_invert(esp_lcd_panel_t *panel, bool invert)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    return tx(st, invert ? LCD_CMD_INVON : LCD_CMD_INVOFF, NULL, 0);
}

static esp_err_t panel_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    if (mirror_x) st->madctl_val |= LCD_CMD_MX_BIT;
    else st->madctl_val &= ~LCD_CMD_MX_BIT;
    if (mirror_y) st->madctl_val |= LCD_CMD_MY_BIT;
    else st->madctl_val &= ~LCD_CMD_MY_BIT;
    return tx(st, LCD_CMD_MADCTL, (uint8_t[]) { st->madctl_val }, 1);
}

static esp_err_t panel_swap_xy(esp_lcd_panel_t *panel, bool swap_axes)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    if (swap_axes) st->madctl_val |= LCD_CMD_MV_BIT;
    else st->madctl_val &= ~LCD_CMD_MV_BIT;
    return tx(st, LCD_CMD_MADCTL, (uint8_t[]) { st->madctl_val }, 1);
}

static esp_err_t panel_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    st->x_gap = x_gap;
    st->y_gap = y_gap;
    return ESP_OK;
}

static esp_err_t panel_disp_on_off(esp_lcd_panel_t *panel, bool on_off)
{
    st7796_panel_t *st = __containerof(panel, st7796_panel_t, base);
    return tx(st, on_off ? LCD_CMD_DISPON : LCD_CMD_DISPOFF, NULL, 0);
}

esp_err_t esp_lcd_new_panel_st7796(const esp_lcd_panel_io_handle_t io,
                                   const esp_lcd_panel_dev_config_t *panel_dev_config,
                                   esp_lcd_panel_handle_t *ret_panel)
{
    ESP_RETURN_ON_FALSE(io && panel_dev_config && ret_panel, ESP_ERR_INVALID_ARG, TAG, "invalid arg");
    st7796_panel_t *st = calloc(1, sizeof(*st));
    ESP_RETURN_ON_FALSE(st, ESP_ERR_NO_MEM, TAG, "no mem");

    if (panel_dev_config->reset_gpio_num >= 0) {
        gpio_config_t io_conf = {
            .mode = GPIO_MODE_OUTPUT,
            .pin_bit_mask = 1ULL << panel_dev_config->reset_gpio_num,
        };
        esp_err_t err = gpio_config(&io_conf);
        if (err != ESP_OK) {
            free(st);
            return err;
        }
    }

    switch (panel_dev_config->rgb_ele_order) {
    case LCD_RGB_ELEMENT_ORDER_RGB:
        st->madctl_val = 0;
        break;
    case LCD_RGB_ELEMENT_ORDER_BGR:
        st->madctl_val = LCD_CMD_BGR_BIT;
        break;
    default:
        free(st);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (panel_dev_config->bits_per_pixel != 16) {
        free(st);
        return ESP_ERR_NOT_SUPPORTED;
    }
    st->colmod_val = 0x55;
    st->io = io;
    st->reset_gpio_num = panel_dev_config->reset_gpio_num;
    st->reset_level = panel_dev_config->flags.reset_active_high;
    st->base.del = panel_del;
    st->base.reset = panel_reset;
    st->base.init = panel_init;
    st->base.draw_bitmap = panel_draw;
    st->base.invert_color = panel_invert;
    st->base.mirror = panel_mirror;
    st->base.swap_xy = panel_swap_xy;
    st->base.set_gap = panel_set_gap;
    st->base.disp_on_off = panel_disp_on_off;
    *ret_panel = &st->base;
    return ESP_OK;
}
