# Pulse oximetry of the motherBoard (step C1 of E1.2), the part with no
# hardware: what goes to the display (CTRL,PROBE, CTRL,VIT, CTRL,PPG) and when.
# The measurement itself is the library incunest_afe4490, which only the
# motherBoard project links. Pure logic: it also builds and is tested on a PC
# (host_tests).
idf_component_register(
  SRCS "spo2_link.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
