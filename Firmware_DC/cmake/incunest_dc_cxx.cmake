# Common C++ settings for IncuNest-DC components.
#
# ESP-IDF 6 compiles C++ as gnu++26 by default. IncuNest-DC pins C++17 for its
# own code: it is the standard the current motherBoard firmware was written
# against, and the one MISRA C++:2023 is defined for (MASTERPLAN, requirement 4c).
# Third-party and ESP-IDF components keep their own standard.
#
# Usage, after idf_component_register():
#   include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/incunest_dc_cxx.cmake)
#   incunest_dc_set_cxx_standard(${COMPONENT_LIB})
function(incunest_dc_set_cxx_standard target)
  target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
endfunction()
