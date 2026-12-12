// ST7796 over 4-line SPI. Init sequence is the LCDWiki 3.5 inch table
// (ST7796_Init.txt): sleep-out, RGB565, the vendor gamma, then MADCTL.
#pragma once

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t esp_lcd_new_panel_st7796(const esp_lcd_panel_io_handle_t io,
                                   const esp_lcd_panel_dev_config_t *panel_dev_config,
                                   esp_lcd_panel_handle_t *ret_panel);

#ifdef __cplusplus
}
#endif
