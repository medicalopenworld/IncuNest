/*
 * The NVS of the display (stage D6): its settings (disp_settings.h) and the
 * word kept next to the RTC (disp_rtc.h), and the one task that writes flash.
 *
 * Reads happen once, at start (SettingsStore_Load, before the screens exist:
 * they are built in the stored language). Afterwards the values live in RAM.
 *
 * A change is applied to RAM at once and written by a low-priority task: no
 * flash write ever runs with the LVGL lock held or in the link task (a write
 * stops the cache for milliseconds; ARQ-LOCK-001 of the plan of the display).
 * A write that fails puts the setting back as it was and counts a failure,
 * which the screens tell the operator (SettingsStore_Status().failures).
 *
 * The same task writes the RTC: first the chip, then rtc_tz, so that a power
 * cut between the two leaves a good time with an old zone rather than a new
 * zone next to a time that was never written.
 */
#pragma once

#include <cstdint>

#include "disp_rtc.h"
#include "disp_settings.h"

// Initialises NVS and reads everything. Never erases: the NVS holds the
// settings of the unit. Call once, before the user interface starts.
void SettingsStore_Load(void);

// Creates the queue and the writing task. Call once, after the panel is up.
void SettingsStore_Start(void);

// The settings in force (a copy). Any task.
DispSettings SettingsStore_Get(void);

// Changes one setting: RAM now, flash soon. false, changing nothing, for a
// value out of range or when the write cannot be queued.
bool SettingsStore_Set(DispSettingKey key, uint8_t value);

// The word read from rtc_tz at start ("not known" if none).
RtcStoredTz SettingsStore_RtcTzAtBoot(void);

// Queues the writing of the RTC: `epoch` was the time at `at_ms` (esp_timer
// milliseconds), the chip gets it moved on by the wait in the queue; then
// rtc_tz gets `tz`. false if it cannot be queued.
bool SettingsStore_QueueRtcWrite(uint32_t epoch, uint32_t at_ms, const RtcStoredTz &tz);

// The outcome of the last queued RTC write, once: true when there is one.
struct RtcWriteOutcome {
  bool chip_ok;     // the chip took the time
  bool tz_ok;       // rtc_tz was stored (only tried after the chip)
  uint32_t epoch;   // what the chip holds since at_ms
  uint32_t at_ms;
  RtcStoredTz tz;
};
bool SettingsStore_TakeRtcOutcome(RtcWriteOutcome *out);

struct SettingsStoreStatus {
  bool nvs_ok;         // nvs_flash_init() worked
  int load_writes;     // keys written by the load (0 on a normal start)
  int load_errors;
  uint32_t writes;     // flash writes done since start (settings and rtc_tz)
  uint32_t failures;   // of those, the ones that failed (settings only)
  uint32_t rtc_writes; // times the chip was written
  uint32_t rtc_errors;
  uint32_t max_write_ms; // the longest single job
};
void SettingsStore_Status(SettingsStoreStatus *out);

// For the bench: type of a key of hmi_cfg as NVS holds it ("u8", "u32", ...;
// "-" when missing) and its value when it is a number.
const char *SettingsStore_KeyType(const char *key, uint32_t *value);
