# Baby profiles of the motherBoard (step C2 of E1.2): how they are kept (NVS
# and files, same layout as the current firmware), the messages of the baby
# assistant of the display, the baby in charge and the minutes of therapy.
# Pure logic on two interfaces (KvStore, BabyFs), no hardware and no RTOS: it
# also builds and is tested on a PC (host_tests).
idf_component_register(
  SRCS "baby_store.cpp" "baby_session.cpp"
  INCLUDE_DIRS "include"
  REQUIRES incunest_dc_logic incunest_dc_settings
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
incunest_dc_set_cxx_standard(${COMPONENT_LIB})
