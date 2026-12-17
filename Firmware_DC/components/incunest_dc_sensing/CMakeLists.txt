# Signal processing of the sensors of the motherBoard (step A4 of E1.2): own
# Butterworth filter, skin probe chain, fan tachometer. Pure logic, tested on
# a PC (host_tests).
idf_component_register(
  SRCS "skin_probe.cpp" "skin_chain.cpp" "charger_adc.cpp" "fan_speed.cpp"
  INCLUDE_DIRS "include"
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
