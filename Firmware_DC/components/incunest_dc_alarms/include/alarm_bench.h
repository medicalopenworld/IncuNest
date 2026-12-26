/*
 * Bench aids of the alarm system: measurements made up for the alarm checks,
 * and the text commands that ask for them. A development aid, reachable only
 * through the bench network (CONFIG_INCUNEST_DC_BENCH_NET), never part of the
 * product.
 *
 * A made-up measurement replaces what the ALARM CHECKS see, nothing else:
 * telemetry and (from block B on) the control loops keep reading the real
 * sensors. It can therefore hide a real alarm, so every one of them ends by
 * itself: after kSimDefaultMs, or after the time given with `for=`, the
 * checks see the real measurement again.
 *
 * Command text, words separated by spaces:
 *   air=41.5   skin=38   hum=20   volt=7.5   made-up measurement
 *   air=fail   skin=fail                     the sensor stops giving readings
 *   mains=1    mains=0                       the mains read as present / absent
 *   mains=fail                               no valid reading of the mains
 *   hmon=fail  hmon=1                        the current monitor of the heater
 *                                            read as lost / as answering
 *   air=real   skin=real  hum=real volt=real mains=real hmon=real   back to the
 *                                            real one
 *   for=120                                  seconds the made-up ones last
 *   clear                                    every measurement back to real
 *   force=12   release=12   release=all      condition declared present
 *   window=0                                 minutes left of the stabilisation
 *                                            window (0: closed, 30: just begun),
 *                                            and of the one of the humidity
 */
#pragma once

#include <cstdint>

#include "alarm_detectors.h"
#include "alarm_ids.h"

enum class SimChannel : uint8_t { Air, Skin, Humidity, Voltage, Mains, HeaterMonitor };
inline constexpr int kSimChannels = 6;

enum class SimMode : uint8_t { Real, Value, Fail };

inline constexpr uint32_t kSimDefaultMs = 10u * 60u * 1000u;
inline constexpr uint32_t kSimMaxMs     = 60u * 60u * 1000u;

struct AlarmBenchCommand {
  enum class Kind : uint8_t { Sim, ClearSim, Force, Release, ReleaseAll, Window };
  Kind kind;
  SimChannel channel; // Sim
  SimMode mode;       // Sim
  float value;        // Sim, mode Value
  uint32_t last_ms;   // Sim: how long it lasts
  AlarmId id;         // Force, Release
  uint16_t minutes;   // Window
};

inline constexpr int kAlarmBenchMaxCommands = 8;

// Parses a command text into at most `max` commands. false, and *count = 0,
// if any word is not understood: nothing of a text with a mistake is applied.
bool alarmBenchParse(const char *text, AlarmBenchCommand *out, int max, int *count);

class AlarmSim {
 public:
  void set(SimChannel channel, SimMode mode, float value, uint32_t now_ms, uint32_t last_ms);
  void clear();

  // Replaces in `in` the measurements made up at this moment, and forgets the
  // ones whose time is over. Returns whether any is in force.
  bool apply(AlarmInputs *in, uint32_t now_ms);

  SimMode mode(SimChannel channel) const { return slots_[static_cast<int>(channel)].mode; }
  float value(SimChannel channel) const { return slots_[static_cast<int>(channel)].value; }
  // Time left of a made-up measurement, 0 if the channel is real.
  uint32_t leftMs(SimChannel channel, uint32_t now_ms) const;

 private:
  struct Slot {
    SimMode mode      = SimMode::Real;
    float value       = 0.0f;
    bool held         = false; // Fail after Value: `value` is the last good reading
    uint32_t since_ms = 0;
    uint32_t last_ms  = 0;
  };
  Slot slots_[kSimChannels];
};
