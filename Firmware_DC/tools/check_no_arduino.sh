#!/bin/sh
# Fails if the Arduino framework or PlatformIO shows up under Firmware_DC/.
# MASTERPLAN requirements 1 and 2: IncuNest-DC builds with ESP-IDF only
# (idf.py + CMake), with no Arduino and no layer of its own imitating it.
#
# Run from the repository root:  sh Firmware_DC/tools/check_no_arduino.sh
set -u

ROOT="Firmware_DC"
status=0

# 1. No source file includes Arduino.h.
hits=$(grep -rnE '^[[:space:]]*#[[:space:]]*include[[:space:]]*[<"]Arduino\.h[>"]' "$ROOT" \
  --include='*.c' --include='*.h' --include='*.cpp' --include='*.hpp' --include='*.cc' \
  --include='*.ino' --exclude-dir=build --exclude-dir=managed_components)
if [ -n "$hits" ]; then
  echo "ERROR: Arduino.h is included under $ROOT/:"
  echo "$hits"
  status=1
fi

# 2. No PlatformIO project file and no Arduino sketch.
files=$(find "$ROOT" \( -name build -o -name managed_components \) -prune -o \
  \( -name 'platformio.ini' -o -name 'library.json' -o -name 'library.properties' -o -name '*.ino' \) -print)
if [ -n "$files" ]; then
  echo "ERROR: PlatformIO or Arduino project files under $ROOT/:"
  echo "$files"
  status=1
fi

# 3. The managed dependencies do not bring the Arduino core in.
deps=$(grep -rnE 'arduino-esp32|framework[[:space:]]*=[[:space:]]*arduino' "$ROOT" \
  --include='idf_component.yml' --include='dependencies.lock' --include='CMakeLists.txt' \
  --exclude-dir=build --exclude-dir=managed_components)
if [ -n "$deps" ]; then
  echo "ERROR: the Arduino core appears as a dependency under $ROOT/:"
  echo "$deps"
  status=1
fi

[ "$status" -eq 0 ] && echo "OK: no Arduino and no PlatformIO under $ROOT/."
exit "$status"
