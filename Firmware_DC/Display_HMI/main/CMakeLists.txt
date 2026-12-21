# Images and fonts of the screens, converted to C arrays (ui/assets): every
# file there is built in, so adding one is enough.
file(GLOB UI_ASSETS "${CMAKE_CURRENT_LIST_DIR}/ui/assets/*.c")

idf_component_register(
  SRCS
    "app_main.cpp"
    "debug/hmi_state.cpp"
    "debug/screen_grab.cpp"
    "drivers/gt911.cpp"
    "drivers/lcd_panel.cpp"
    "drivers/rtc_pcf8563.cpp"
    "drivers/stc8.cpp"
    "system/disp_fs.cpp"
    "system/i2c_bus.cpp"
    "system/settings_store.cpp"
    "system/trend_persist.cpp"
    "tasks/CommTask.cpp"
    "tasks/UITask.cpp"
    "ui/ui_root.cpp"
    "ui/screen_main.cpp"
    "ui/screen_lock.cpp"
    "ui/alarm_layer.cpp"
    "ui/link_lost_layer.cpp"
    "ui/photo_warning.cpp"
    "ui/confirm_off.cpp"
    "ui/menu_dialog.cpp"
    "ui/baby_screen.cpp"
    "ui/baby_widgets.cpp"
    "ui/baby_identity.cpp"
    "ui/baby_wizard.cpp"
    "ui/baby_exit.cpp"
    "ui/settings_dialog.cpp"
    "ui/time_dialog.cpp"
    "ui/trend_dialog.cpp"
    "ui/service_dialog.cpp"
    "ui/hw_test_dialog.cpp"
    ${UI_ASSETS}
  INCLUDE_DIRS "."
  PRIV_REQUIRES
    incunest_dc_bench
    incunest_dc_diag
    incunest_dc_display_logic
    incunest_dc_i18n
    incunest_dc_logic
    incunest_dc_nvs_kv
    incunest_dc_settings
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
    esp_partition
    # Not called from main, but required here: with MINIMAL_BUILD a component
    # nobody requires is left out together with its Kconfig options, and the
    # PSRAM and core dump lines of sdkconfig.defaults would be silently ignored.
    esp_psram
    espcoredump
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
