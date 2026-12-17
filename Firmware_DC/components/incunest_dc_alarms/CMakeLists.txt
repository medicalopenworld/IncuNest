# Alarm system of the motherBoard (step A5 of E1.2): detectors of the
# conditions, sound of the buzzer and the engine that runs a cycle. Pure
# logic on top of incunest_dc_logic, tested on a PC (host_tests).
idf_component_register(
  SRCS "alarm_detectors.cpp" "alarm_buzzer.cpp" "alarm_engine.cpp" "alarm_bench.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic incunest_dc_control
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
