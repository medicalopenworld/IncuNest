idf_component_register(
  SRCS
    "app_main.cpp"
    "debug/board_state.cpp"
    "drivers/ads1110.cpp"
    "drivers/bq25730.cpp"
    "drivers/ina3221.cpp"
    "drivers/sensirion.cpp"
    "modules/sensors/room_sensor.cpp"
    "modules/sensors/skin_probe.cpp"
    "system/board_gpio.cpp"
    "system/board_sensors.cpp"
    "system/i2c_bus.cpp"
    "system/initHardware.cpp"
    "system/power_rails.cpp"
  INCLUDE_DIRS "."
  PRIV_REQUIRES
    incunest_dc_bench
    incunest_dc_diag
    esp_driver_gpio
    esp_driver_i2c
    esp_hal_usb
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
