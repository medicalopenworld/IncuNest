# Settings of the motherBoard kept in NVS, compatible with the current
# firmware (step A2 of E1.2). Pure logic: NVS is reached through KvStore,
# implemented on NVS by the motherBoard and on memory by the host tests.
idf_component_register(
  SRCS "settings.cpp" "service_store.cpp" "usage_hours.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
