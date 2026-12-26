# IncuNest-DC motherBoard (V19 board, ESP32-S3-WROOM-1-N8R2) — ESP-IDF project.
#
# Build:  idf.py -C Firmware_DC/motherBoard build
# The ESP-IDF version is pinned in main/idf_component.yml and recorded in
# dependencies.lock: a different version stops the build.
cmake_minimum_required(VERSION 3.22)

# Code shared by the two boards.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

# Version of this board, major.minor.patch (Firmware_DC/README.md, "Versiones").
# It goes up in the same pull request that changes what this image does.
set(PROJECT_VER "0.3.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Build only what main requires, directly or indirectly. Keeps the binary and
# the list of third-party code (SBOM) down to what the firmware really uses.
idf_build_set_property(MINIMAL_BUILD ON)

# Task priorities of the pulse oximeter library (incunest_afe4490), the ones of
# the current firmware (platformio.ini there): acquisition above everything of
# the firmware, HR2/HR3 and the diagnostics below the link with the display.
# Global, because the header of the library reads them wherever it is included.
idf_build_set_property(COMPILE_DEFINITIONS "INCUNEST_AFE4490_TASK_PRIORITY=11" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "INCUNEST_AFE4490_HR23_TASK_PRIORITY=4" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "INCUNEST_AFE4490_DIAG_TASK_PRIORITY=3" APPEND)

project(incunest_dc_motherboard)
