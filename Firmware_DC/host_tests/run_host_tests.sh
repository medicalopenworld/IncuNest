#!/bin/sh
# Builds and runs the host tests of Firmware_DC. Run from the repository root,
# with ESP-IDF's environment loaded (IDF_PATH: Unity comes from there):
#   . "$IDF_PATH/export.sh" && sh Firmware_DC/host_tests/run_host_tests.sh
set -eu

SRC="Firmware_DC/host_tests"
BUILD="$SRC/build"

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure
