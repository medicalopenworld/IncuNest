/*
 * Settings of the unit kept in NVS, shared with the current firmware (same
 * namespaces, keys and types): loaded once at boot by incunest_dc_settings on
 * the board's NVS. A normal boot only reads; the first boot of a unit that was
 * never initialised writes the defaults, as the current firmware does.
 *
 * What a reset would restore (the therapy that was running) is decided here
 * but not applied: no actuator moves in block A of E1.2.
 */
#pragma once

#include <cstddef>

#include "settings.h"

// Initialises NVS (never erasing it), decides from the reset reason whether
// the therapy would be restored, and loads the settings. Call once, early.
const DeviceSettings &storedSettingsLoad(void);

// The settings loaded at boot, and what the load found.
const DeviceSettings &storedSettings(void);
const SettingsLoadReport &storedSettingsReport(void);

// JSON object with the settings and the report, for /debug/state. Returns the
// length written, 0 if it does not fit.
size_t storedSettingsJson(char *buf, size_t len);
