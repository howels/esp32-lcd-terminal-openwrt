idf_component_register(
    SRCS "esp_lcd_axs15231b.c" "esp_lcd_touch.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_gpio freertos
)
