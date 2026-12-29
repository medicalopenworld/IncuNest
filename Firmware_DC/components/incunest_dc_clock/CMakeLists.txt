# The wall clock kept across a restart of the motherBoard (finding PRB-80): what
# is written to memory that a restart does not clear, and whether it can give
# the time back after the restart. Pure logic: it also builds and is tested on
# a PC (host_tests). Reading the RTC counter and the memory itself is done by
# system_clock in the motherBoard project.
idf_component_register(
  SRCS "clock_keep.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
