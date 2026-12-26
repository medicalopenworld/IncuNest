# Control of the actuators of the motherBoard (block B of E1.2): the PID
# regulator, the fan, the heater, the humidifier, the phototherapy lamp with
# its timer and the bench orders. Pure logic, no hardware and no RTOS: it also
# builds and is tested on a PC (host_tests).
idf_component_register(
  SRCS "pid_v1.cpp" "fan_control.cpp" "fan_selftest.cpp" "heater_control.cpp"
       "heater_selftest.cpp" "heater_stuck.cpp" "humidifier_control.cpp" "phototherapy_control.cpp"
       "phototherapy_timer.cpp" "actuator_bench.cpp" "hw_test_judge.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})