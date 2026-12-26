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
    "modules/baby/baby_files.cpp"
    "modules/baby/baby_module.cpp"
    "modules/spo2/spo2_module.cpp"
    "modules/sensors/room_sensor.cpp"
    "modules/sensors/sensors_module.cpp"
    "modules/sensors/fan_tach_input.cpp"
    "system/board_gpio.cpp"
    "system/board_sensors.cpp"
    "system/i2c_bus.cpp"
    "system/initHardware.cpp"
    "system/power_rails.cpp"
    "system/stored_settings.cpp"
    "system/system_clock.cpp"
    "system/wifi_manager.cpp"
    "system/tb_client.cpp"
    "system/remote_restart.cpp"
    "system/tb_ota_client.cpp"
    "system/crash_reporter.cpp"
    "system/hw_test.cpp"
    "system/family_state.cpp"
    "system/ppg_snapshot.cpp"
    "system/modem_manager.cpp"
    "system/sim_activator.cpp"
    "tasks/CommTask.cpp"
  INCLUDE_DIRS "."
  PRIV_REQUIRES
    incunest_dc_bench
    incunest_dc_diag
    incunest_dc_protocol
    incunest_dc_settings
    incunest_dc_nvs_kv
    incunest_dc_hmi_link
    incunest_dc_sensing
    incunest_dc_power
    incunest_dc_alarms
    incunest_dc_control
    incunest_dc_baby
    incunest_dc_spo2
    incunest_dc_clock
    incunest_dc_net
    esp_wifi
    espcoredump
    espressif__mqtt
    espressif__esp_modem
    esp-tls
    esp_timer
    esp_http_client
    mbedtls
    esp_netif
    esp_event
    lwip
    app_update
    incunest_afe4490
    esp_timer
    esp_driver_gpio
    esp_driver_i2c
    esp_driver_ledc
    esp_driver_spi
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

# The provisioning key and secret of ThingsBoard (E1.3) and the key of the
# Onomondo API (E1.4) live in motherBoard/Credentials.h, a local file that
# git ignores (**/Credentials.h) and CI never has. Without it the build still
# works: the unit then cannot register itself, only connect with a token it
# already has, and the SIM step of the hardware test warns "no key". Run
# `idf.py reconfigure` after creating or deleting the file.
set(DC_CREDENTIALS_H "${CMAKE_CURRENT_LIST_DIR}/../Credentials.h")
if(EXISTS "${DC_CREDENTIALS_H}")
  message(STATUS "IncuNest-DC: ThingsBoard provisioning secrets found (Credentials.h)")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE DC_HAVE_TB_CREDENTIALS=1)
  target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
endif()

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
