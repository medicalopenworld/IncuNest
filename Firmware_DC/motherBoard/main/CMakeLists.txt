idf_component_register(
  SRCS
    "app_main.cpp"
    "debug/board_state.cpp"
    "drivers/ads1110.cpp"
    "drivers/bq25730.cpp"
    "drivers/buzzer.cpp"
    "drivers/fan_pwm.cpp"
    "drivers/heater_pwm.cpp"
    "drivers/ina3221.cpp"
    "drivers/lamp_pwm.cpp"
    "drivers/sensirion.cpp"
    "modules/actuators/actuators_module.cpp"
    "modules/alarms/alarms_module.cpp"
    "modules/sensors/room_sensor.cpp"
    "modules/sensors/sensors_module.cpp"
    "modules/sensors/fan_tach_input.cpp"
    "system/board_gpio.cpp"
    "system/board_sensors.cpp"
    "system/i2c_bus.cpp"
    "system/initHardware.cpp"
    "system/power_rails.cpp"
    "system/nvs_kv_store.cpp"
    "system/stored_settings.cpp"
    "system/system_clock.cpp"
    "tasks/CommTask.cpp"
  INCLUDE_DIRS "."
  PRIV_REQUIRES
    incunest_dc_bench
    incunest_dc_diag
    incunest_dc_protocol
    incunest_dc_settings
    incunest_dc_hmi_link
    incunest_dc_sensing
    incunest_dc_power
    incunest_dc_alarms
    incunest_dc_control
    esp_timer
    esp_driver_gpio
    esp_driver_i2c
    esp_driver_ledc
    esp_driver_uart
    nvs_flash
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
