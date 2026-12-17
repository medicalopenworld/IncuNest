# Texts of the user interface in the four languages of the unit (ES, EN, FR,
# PT), copied from the current display (Firmware/Display_HMI/include/ui and
# src/ui/i18n.cpp). Pure C++: also built and tested on a PC (test_dc_i18n).
# The order of the languages is part of the protocol and of NVS (Language of
# control_types.h).
idf_component_register(
  SRCS "i18n.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
