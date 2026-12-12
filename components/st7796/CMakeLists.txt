idf_component_register(
    SRCS "esp_lcd_st7796.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_gpio freertos
)
