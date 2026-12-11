idf_component_register(
  SRCS
    "app_main.cpp"
    "debug/hmi_state.cpp"
    "drivers/backlight.cpp"
    "drivers/gt911.cpp"
    "drivers/lcd_panel.cpp"
    "drivers/rtc_pcf8563.cpp"
    "drivers/rtc_pcf8563_codec.cpp"
    "system/i2c_bus.cpp"
    "system/rtc_store.cpp"
    "tasks/CommTask.cpp"
    "tasks/UITask.cpp"
    "ui/main_screen.cpp"
  INCLUDE_DIRS "."
  PRIV_REQUIRES
    incunest_dc_bench
    incunest_dc_diag
    incunest_dc_protocol
    lvgl
    esp_driver_i2c
    esp_driver_uart
    esp_lcd
    esp_timer
    nvs_flash
    esp_app_format
    esp_system
    spi_flash
    # Not called from main, but required here: with MINIMAL_BUILD a component
    # nobody requires is left out together with its Kconfig options, and the
    # PSRAM and core dump lines of sdkconfig.defaults would be silently ignored.
    esp_psram
    espcoredump
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
