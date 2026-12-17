# Host tests of the pure logic of IncuNest-DC (components/incunest_dc_logic).
# No PlatformIO and no board: plain CMake and Unity, built with the PC's C++
# compiler. Each test_*/ directory is one suite with its own main(), as in the
# current firmware (Firmware/motherBoard/test), from which they are ported.
#
#   cmake -S Firmware_DC/host_tests -B Firmware_DC/host_tests/build -G Ninja
#   cmake --build Firmware_DC/host_tests/build
#   ctest --test-dir Firmware_DC/host_tests/build --output-on-failure
#
# Or: Firmware_DC/host_tests/run_host_tests.ps1 (Windows) / run_host_tests.sh.
#
# Needs IDF_PATH (Unity is taken from ESP-IDF, so its version is pinned with
# ESP-IDF's) and network access the first time (ArduinoJson).
cmake_minimum_required(VERSION 3.22)
project(incunest_dc_host_tests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_C_STANDARD 11)

set(DC_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(LOGIC_ROOT "${DC_ROOT}/components/incunest_dc_logic")

# ---- Unity, from ESP-IDF ---------------------------------------------------
if(NOT DEFINED ENV{IDF_PATH})
  message(FATAL_ERROR "IDF_PATH is not set: run ESP-IDF's export script first.")
endif()
set(UNITY_SRC "$ENV{IDF_PATH}/components/unity/unity/src")
if(NOT EXISTS "${UNITY_SRC}/unity.c")
  message(FATAL_ERROR "Unity not found in ${UNITY_SRC}")
endif()
add_library(unity STATIC "${UNITY_SRC}/unity.c")
target_include_directories(unity PUBLIC "${UNITY_SRC}")
# The suites compare floats and some doubles, as under PlatformIO.
target_compile_definitions(unity PUBLIC UNITY_INCLUDE_DOUBLE UNITY_SUPPORT_64)

# ---- ArduinoJson 6.21.5, the version the current firmware pins -------------
include(FetchContent)
FetchContent_Declare(arduinojson
  GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
  GIT_TAG v6.21.5
  GIT_SHALLOW TRUE)
FetchContent_GetProperties(arduinojson)
if(NOT arduinojson_POPULATED)
  FetchContent_Populate(arduinojson)
endif()

# ---- Code under test ---------------------------------------------------------
include("${LOGIC_ROOT}/sources.cmake")
list(TRANSFORM INCUNEST_DC_LOGIC_SRCS PREPEND "${LOGIC_ROOT}/")
add_library(incunest_dc_logic STATIC ${INCUNEST_DC_LOGIC_SRCS})
target_include_directories(incunest_dc_logic PUBLIC
  "${LOGIC_ROOT}"
  "${LOGIC_ROOT}/include"
  "${LOGIC_ROOT}/shared/include"
  "${DC_ROOT}/components/incunest_dc_protocol/include"
  "${arduinojson_SOURCE_DIR}/src")
# NATIVE_TEST: the define the current firmware's host build used; some modules
# expose test hooks under it.
target_compile_definitions(incunest_dc_logic PUBLIC NATIVE_TEST)
target_compile_options(incunest_dc_logic PRIVATE -Wall -Wextra)

# ---- Settings of the motherBoard (pure part, on a KvStore) -------------------
set(SETTINGS_ROOT "${DC_ROOT}/components/incunest_dc_settings")
add_library(incunest_dc_settings STATIC "${SETTINGS_ROOT}/settings.cpp"
  "${SETTINGS_ROOT}/service_store.cpp" "${SETTINGS_ROOT}/usage_hours.cpp")
target_include_directories(incunest_dc_settings PUBLIC "${SETTINGS_ROOT}/include")
target_link_libraries(incunest_dc_settings PUBLIC incunest_dc_logic)
target_compile_options(incunest_dc_settings PRIVATE -Wall -Wextra)

# ---- Link with the display (pure part) ----------------------------------------
set(HMI_LINK_ROOT "${DC_ROOT}/components/incunest_dc_hmi_link")
add_library(incunest_dc_hmi_link STATIC "${HMI_LINK_ROOT}/hmi_link.cpp"
                                        "${HMI_LINK_ROOT}/hmi_alarms.cpp")
target_include_directories(incunest_dc_hmi_link PUBLIC "${HMI_LINK_ROOT}/include")
target_link_libraries(incunest_dc_hmi_link PUBLIC incunest_dc_settings)
target_compile_options(incunest_dc_hmi_link PRIVATE -Wall -Wextra)

# ---- Sensing: filters and signal chains (pure part) ---------------------------
set(SENSING_ROOT "${DC_ROOT}/components/incunest_dc_sensing")
file(GLOB SENSING_SRCS "${SENSING_ROOT}/*.cpp")
add_library(incunest_dc_sensing INTERFACE)
target_include_directories(incunest_dc_sensing INTERFACE "${SENSING_ROOT}/include")
if(SENSING_SRCS)
  add_library(incunest_dc_sensing_impl STATIC ${SENSING_SRCS})
  target_include_directories(incunest_dc_sensing_impl PUBLIC "${SENSING_ROOT}/include")
  target_link_libraries(incunest_dc_sensing_impl PUBLIC incunest_dc_logic)
  target_compile_options(incunest_dc_sensing_impl PRIVATE -Wall -Wextra)
  target_link_libraries(incunest_dc_sensing INTERFACE incunest_dc_sensing_impl)
endif()

# ---- Control of the actuators: PID, fan, bench orders (pure part) -------------
set(CONTROL_ROOT "${DC_ROOT}/components/incunest_dc_control")
file(GLOB CONTROL_SRCS "${CONTROL_ROOT}/*.cpp")
add_library(incunest_dc_control STATIC ${CONTROL_SRCS})
target_include_directories(incunest_dc_control PUBLIC "${CONTROL_ROOT}/include")
target_link_libraries(incunest_dc_control PUBLIC incunest_dc_logic)
target_compile_options(incunest_dc_control PRIVATE -Wall -Wextra)

# ---- Alarm system: detectors, buzzer, engine (pure part) ----------------------
set(ALARMS_ROOT "${DC_ROOT}/components/incunest_dc_alarms")
file(GLOB ALARMS_SRCS "${ALARMS_ROOT}/*.cpp")
add_library(incunest_dc_alarms STATIC ${ALARMS_SRCS})
target_include_directories(incunest_dc_alarms PUBLIC "${ALARMS_ROOT}/include")
target_link_libraries(incunest_dc_alarms PUBLIC incunest_dc_logic incunest_dc_control)
target_compile_options(incunest_dc_alarms PRIVATE -Wall -Wextra)

# ---- Power supply: charger configuration and supervisor (pure part) -----------
set(POWER_ROOT "${DC_ROOT}/components/incunest_dc_power")
file(GLOB POWER_SRCS "${POWER_ROOT}/*.cpp")
add_library(incunest_dc_power STATIC ${POWER_SRCS})
target_include_directories(incunest_dc_power PUBLIC "${POWER_ROOT}/include")
target_link_libraries(incunest_dc_power PUBLIC incunest_dc_logic incunest_dc_sensing)
target_compile_options(incunest_dc_power PRIVATE -Wall -Wextra)

# ---- Baby profiles: store, assistant, minutes of therapy (pure part) ----------
set(BABY_ROOT "${DC_ROOT}/components/incunest_dc_baby")
file(GLOB BABY_SRCS "${BABY_ROOT}/*.cpp")
add_library(incunest_dc_baby STATIC ${BABY_SRCS})
target_include_directories(incunest_dc_baby PUBLIC "${BABY_ROOT}/include")
target_link_libraries(incunest_dc_baby PUBLIC incunest_dc_logic incunest_dc_settings)
target_compile_options(incunest_dc_baby PRIVATE -Wall -Wextra)

# ---- Pulse oximetry: what goes to the display (pure part) ----------------------
set(SPO2_ROOT "${DC_ROOT}/components/incunest_dc_spo2")
file(GLOB SPO2_SRCS "${SPO2_ROOT}/*.cpp")
add_library(incunest_dc_spo2 STATIC ${SPO2_SRCS})
target_include_directories(incunest_dc_spo2 PUBLIC "${SPO2_ROOT}/include")
target_link_libraries(incunest_dc_spo2 PUBLIC incunest_dc_logic)
target_compile_options(incunest_dc_spo2 PRIVATE -Wall -Wextra)

# ---- Wall clock kept across a restart (pure part) -----------------------------
set(CLOCK_ROOT "${DC_ROOT}/components/incunest_dc_clock")
file(GLOB CLOCK_SRCS "${CLOCK_ROOT}/*.cpp")
add_library(incunest_dc_clock STATIC ${CLOCK_SRCS})
target_include_directories(incunest_dc_clock PUBLIC "${CLOCK_ROOT}/include")
target_link_libraries(incunest_dc_clock PUBLIC incunest_dc_logic)

# ---- WiFi of the motherBoard (pure part) ------------------------------------
set(NET_ROOT "${DC_ROOT}/components/incunest_dc_net")
file(GLOB NET_SRCS "${NET_ROOT}/*.cpp")
add_library(incunest_dc_net STATIC ${NET_SRCS})
target_include_directories(incunest_dc_net PUBLIC "${NET_ROOT}/include")
target_link_libraries(incunest_dc_net PUBLIC incunest_dc_logic)
target_compile_options(incunest_dc_clock PRIVATE -Wall -Wextra)
target_compile_options(incunest_dc_net PRIVATE -Wall -Wextra)

# ---- Display: reading the board, commands, link, alarms (pure part) ---------
set(DISP_ROOT "${DC_ROOT}/components/incunest_dc_display_logic")
file(GLOB DISP_SRCS "${DISP_ROOT}/*.cpp")
add_library(incunest_dc_display_logic STATIC ${DISP_SRCS})
target_include_directories(incunest_dc_display_logic PUBLIC "${DISP_ROOT}/include")
target_link_libraries(incunest_dc_display_logic PUBLIC incunest_dc_logic incunest_dc_settings)
target_compile_options(incunest_dc_display_logic PRIVATE -Wall -Wextra)

# ---- Display: texts in the four languages -------------------------------------
set(I18N_ROOT "${DC_ROOT}/components/incunest_dc_i18n")
add_library(incunest_dc_i18n STATIC "${I18N_ROOT}/i18n.cpp")
target_include_directories(incunest_dc_i18n PUBLIC "${I18N_ROOT}/include")
target_link_libraries(incunest_dc_i18n PUBLIC incunest_dc_logic)
target_compile_options(incunest_dc_i18n PRIVATE -Wall -Wextra)

# ---- One executable per suite ------------------------------------------------
enable_testing()
file(GLOB SUITE_DIRS LIST_DIRECTORIES true "${CMAKE_CURRENT_LIST_DIR}/test_*")
foreach(dir ${SUITE_DIRS})
  if(NOT IS_DIRECTORY "${dir}")
    continue()
  endif()
  get_filename_component(suite "${dir}" NAME)
  file(GLOB suite_sources "${dir}/*.cpp" "${dir}/*.c")
  if(NOT suite_sources)
    continue()
  endif()
  add_executable(${suite} ${suite_sources})
  target_include_directories(${suite} PRIVATE "${dir}" "${CMAKE_CURRENT_LIST_DIR}/support")
  target_link_libraries(${suite} PRIVATE incunest_dc_display_logic incunest_dc_i18n incunest_dc_net incunest_dc_clock incunest_dc_spo2 incunest_dc_baby incunest_dc_alarms incunest_dc_control incunest_dc_power incunest_dc_sensing incunest_dc_hmi_link incunest_dc_settings incunest_dc_logic unity)
  add_test(NAME ${suite} COMMAND ${suite})
endforeach()
