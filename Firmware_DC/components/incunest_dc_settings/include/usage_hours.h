/*
 * Hours of use of the device and of each actuator: a port of
 * timeTrackHandler() of the current firmware (src/system/updateData.cpp),
 * on a KvStore.
 *
 * They are the lifetime counters of mb_rt (DeviceSettings::standbyTime,
 * controlActiveTime, heaterActiveTime, fanActiveTime, humidifierActiveTime,
 * phototherapyActiveTime), in hours, the units of the current firmware: a
 * device keeps its counters when it changes firmware, in both directions.
 * The service view of the display shows each actuator's hours since its last
 * service from them (ServiceStore).
 *
 * What counts, as in the current firmware:
 *   - control: any of temperature, humidity or phototherapy on;
 *   - heater and fan: temperature control on;
 *   - humidifier: humidity control on, and the fan too if temperature is off;
 *   - standby: none of the three on.
 * What is different (README.md of this component):
 *   - Phototherapy counts only real exposure, the rule of the minutes of each
 *     baby (lamp driven by its control, no bench order, no lamp fault); the
 *     current firmware counts the order, except a bench test.
 *   - Time is counted continuously. The current firmware adds 15 min every
 *     15 min of one state and restarts that count when the state changes, so
 *     a therapy shorter than 15 min never counted, and the 14 min before each
 *     change were lost.
 *   - Written to NVS every 15 min as today, but only the counters that grew.
 *     A restart loses what was counted since the last write (up to 15 min).
 *
 * Pure logic: tested on a PC.
 */
#pragma once

#include <cstdint>

#include "kv_store.h"
#include "settings.h"

enum UsageCounter : uint8_t {
  USAGE_STANDBY = 0,
  USAGE_CONTROL,
  USAGE_HEATER,
  USAGE_FAN,
  USAGE_HUMIDIFIER,
  USAGE_PHOTO,
  USAGE_COUNT
};

struct UsageInputs {
  bool temperature;    // temperature control on
  bool humidity;       // humidity control on
  bool phototherapy;   // phototherapy on (ordered and running)
  bool photo_exposure; // the lamp really lit by its control
};

class UsageHours {
public:
  // TIME_TRACK_UPDATE_PERIOD of the current firmware.
  static constexpr uint32_t kSavePeriodMs = 15u * 60u * 1000u;

  // Counts `elapsed_ms` with the state of this moment.
  void count(const UsageInputs &in, uint32_t elapsed_ms);

  // Adds what was counted to the counters of `s` and writes to NVS those that
  // grew. A counter whose write fails keeps its time counted, for the next
  // try, and `s` does not change for it. false if any write failed.
  bool save(KvStore &kv, DeviceSettings &s);

  // Time counted and not yet written, ms.
  uint32_t pendingMs(UsageCounter c) const { return c < USAGE_COUNT ? pending_ms_[c] : 0; }

  // The counter of `s` as hours, including what is not yet written.
  float hours(const DeviceSettings &s, UsageCounter c) const;

private:
  uint32_t pending_ms_[USAGE_COUNT] = {};
};
