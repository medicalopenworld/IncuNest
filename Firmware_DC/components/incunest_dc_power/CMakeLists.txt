# Power supply of the motherBoard (block B5 of E1.2): what is written to the
# BQ25730 charger and the supervisor that decides when. Pure logic, no
# hardware and no RTOS: it also builds and is tested on a PC (host_tests).
idf_component_register(
  SRCS "charger_config.cpp" "charger_supervisor.cpp" "battery_persist.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic incunest_dc_sensing
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
