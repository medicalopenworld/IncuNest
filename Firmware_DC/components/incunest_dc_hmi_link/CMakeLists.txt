# What the motherBoard understands of the lines of the Display_HMI and what it
# does with its command (step A3 of E1.2). Pure logic, tested on a PC.
idf_component_register(
  SRCS "hmi_link.cpp" "hmi_alarms.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_settings incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
