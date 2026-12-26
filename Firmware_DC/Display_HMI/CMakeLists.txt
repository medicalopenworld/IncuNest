# IncuNest-DC Display_HMI (CrowPanel 7.0, ESP32-S3, 16 MB flash, 8 MB octal PSRAM) — ESP-IDF project.
#
# Build:  idf.py -C Firmware_DC/Display_HMI build
# The ESP-IDF version is pinned in main/idf_component.yml and recorded in
# dependencies.lock: a different version stops the build.
cmake_minimum_required(VERSION 3.22)

# Code shared by the two boards.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

# Version of this board, major.minor.patch (Firmware_DC/README.md, "Versiones").
# It goes up in the same pull request that changes what this image does.
set(PROJECT_VER "0.2.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Build only what main requires, directly or indirectly. Keeps the binary and
# the list of third-party code (SBOM) down to what the firmware really uses.
idf_build_set_property(MINIMAL_BUILD ON)

# LVGL is configured by main/config/lv_conf.h, the file of the current
# firmware, and not through Kconfig: that keeps the configuration the user
# interface was written against, memory allocator included (LVGL in PSRAM).
idf_build_set_property(COMPILE_DEFINITIONS "LV_KCONFIG_IGNORE" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS
  "LV_CONF_PATH=${CMAKE_CURRENT_LIST_DIR}/main/config/lv_conf.h" APPEND)

project(incunest_dc_display_hmi)
