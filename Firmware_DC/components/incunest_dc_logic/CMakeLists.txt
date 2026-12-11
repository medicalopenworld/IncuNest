# Pure logic of the motherBoard: alarms, control decisions, power policy,
# time, configuration rules... No hardware and no RTOS, so it also builds and
# is tested on a PC (Firmware_DC/host_tests).
#
# Ported from the current firmware without changes; origin and rules in
# README.md. Not required by any firmware yet: each part enters the motherBoard
# when the E1.2 step that uses it does.
#
# Some modules (runtime_config_rules, ppg_snapshot_plan) include
# ArduinoJson. It is a portable header-only JSON library (MIT), not the Arduino
# framework. When the firmware first requires this component, add
# bblanchon/arduinojson 6.21.5 to an idf_component.yml here.
include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

idf_component_register(
  SRCS ${INCUNEST_DC_LOGIC_SRCS}
  INCLUDE_DIRS "." "include" "shared/include"
  REQUIRES incunest_dc_protocol
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
