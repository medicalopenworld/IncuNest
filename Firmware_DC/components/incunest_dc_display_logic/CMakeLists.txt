# Pure logic of the display of IncuNest-DC (stage D1): reading the lines of
# the motherBoard, building commands, watching the link, presenting alarms.
# No hardware, no RTOS and no LVGL, so it also builds and is tested on a PC
# (Firmware_DC/host_tests, suites test_dc_disp_*).
idf_component_register(
  SRCS
    "disp_line_reader.cpp"
    "disp_board_state.cpp"
    "disp_command.cpp"
    "disp_link_watch.cpp"
    "disp_alarm_view.cpp"
    "disp_link_buzzer.cpp"
    "disp_vitals.cpp" "disp_hw_test.cpp"
    "disp_autolock.cpp"
    "disp_profile.cpp"
    "disp_wizard.cpp"
    "disp_rtc.cpp"
    "disp_settings.cpp"
    "disp_time_entry.cpp"
    "disp_service.cpp"
    "disp_trend_types.cpp"
    "disp_trend_store.cpp"
    "disp_trend_events.cpp"
    "disp_trend_clock.cpp"
    "disp_trend_model.cpp"
    "disp_trend_decimate.cpp"
    "disp_trend_policy.cpp"
    "disp_trend_feed.cpp"
    "disp_trend_file.cpp"
    "disp_trend_journal.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic incunest_dc_protocol incunest_dc_settings
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
