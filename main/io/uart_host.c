// uart_host.c — the terminal link on the ESP32-32E.
//
// Type-C on this module is a CH340 wired to UART0 (TX GPIO 1, RX GPIO 3).
// The chip has no USB device controller, so there is no CDC enumeration and
// no DTR the firmware can read: the auto-download circuit consumes DTR.
// A Linux host sees /dev/ttyUSB0. Bytes the host writes are the terminal.
// Bytes this firmware writes (keyboard, terminal replies) go back out UART0.
//
// The console driver installs UART0 with a 256-byte RX buffer during early
// boot. This file replaces that driver with a larger buffer and leaves the
// VFS attached. app_main drops the log level once the panel is up, so later
// ESP_LOG lines do not land in a getty session. Unplug removes power when
// the module is bus-powered, so the host is reported alive for as long as
// the firmware runs.
#include <string.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board_pins.h"
#include "term.h"
#include "usb_cdc.h"

static const char *TAG = "uart";

static volatile uint32_t s_rx_count;

esp_err_t usb_cdc_init(void)
{
    if (uart_is_driver_installed(UART_NUM_0)) {
        uart_driver_delete(UART_NUM_0);
    }

    uart_config_t cfg = {};
    cfg.baud_rate = 115200;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    esp_err_t err = uart_param_config(UART_NUM_0, &cfg);
    if (err != ESP_OK) return err;
    err = uart_set_pin(UART_NUM_0, UART_PIN_TX, UART_PIN_RX,
                       UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) return err;
    err = uart_driver_install(UART_NUM_0, 4096, 1024, 0, NULL, 0);
    if (err != ESP_OK) return err;
    uart_vfs_dev_use_driver(UART_NUM_0);

    ESP_LOGI(TAG, "terminal on UART0, 115200 8N1, CH340 Type-C");
    return ESP_OK;
}

size_t usb_cdc_read(uint8_t *buf, size_t max, uint32_t timeout_ms)
{
    int n = uart_read_bytes(UART_NUM_0, buf, max, pdMS_TO_TICKS(timeout_ms));
    if (n < 0) return 0;
    s_rx_count += (uint32_t)n;
    return (size_t)n;
}

void usb_cdc_write(const uint8_t *data, size_t len)
{
    if (len == 0) return;
    uart_write_bytes(UART_NUM_0, data, len);
}

usb_link_state_t usb_cdc_link_state(void)
{
    // No DTR. The first received byte means a host has opened the port.
    return s_rx_count > 0 ? USB_LINK_OPEN : USB_LINK_MOUNTED;
}

bool usb_cdc_host_alive(void)
{
    return true;
}

uint32_t usb_cdc_rx_count(void) { return s_rx_count; }

void term_reply(const char *s, int len)
{
    if (len < 0) return;
    usb_cdc_write((const uint8_t *)s, (size_t)len);
}
