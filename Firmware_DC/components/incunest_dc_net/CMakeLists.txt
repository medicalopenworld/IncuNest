# The WiFi of the motherBoard, pure part (E1.3): checking and parsing the
# credentials, the bars and commStatus of CTRL,STATE, when to try to join and
# which credentials to use. It also builds and is tested on a PC (host_tests).
# The network task itself, with ESP-IDF, is wifi_manager in the motherBoard
# project.
idf_component_register(
  SRCS "wifi_policy.cpp" "tz_by_ip.cpp" "tb_provision.cpp" "tb_telemetry.cpp" "tb_rpc.cpp" "tb_ota.cpp" "crash_report.cpp" "tb_family.cpp" "json_out.cpp" "modem_link.cpp" "sim_activation.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
