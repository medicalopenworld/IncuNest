/*
 * Settings of the device kept in NVS by the current firmware (namespace
 * "mb_cfg", written there through Arduino Preferences). Read only: nothing
 * is written to NVS in stage E1.1, so the board can go back to the current
 * firmware with its configuration untouched.
 */
#pragma once

#include <cstdint>

struct StoredSettings {
  int32_t serialNumber; // 0 if the unit has none yet
  uint8_t language;     // index of the language of the user interface
};

// Initialises NVS (without ever erasing it) and reads the settings. Missing
// values keep the defaults of the current firmware.
StoredSettings storedSettingsLoad(void);
