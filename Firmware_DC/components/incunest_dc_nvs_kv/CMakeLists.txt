# KvStore on NVS, for the motherBoard and the display: the one implementation
# of incunest_dc_settings' KvStore that touches flash. Not built for the host
# tests, which use FakeKvStore.
idf_component_register(
  SRCS "nvs_kv_store.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_settings
  PRIV_REQUIRES nvs_flash log
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
