/*
 * The faults of the heater that outlive a restart (findings PRB-42 and PRB-88).
 *
 * A heater fault asks for one thing: switch the unit off, check the wiring,
 * switch it on again. In the current firmware, and here until 2026-12-26, a
 * restart that resumes the therapy (a panic, the watchdog, an update: every
 * reset but power-on and brownout) started with no alarm and skipped the
 * start-up test of the heater, so the therapy came back as if nothing had
 * been found.
 *
 * The lock is one byte kept in NVS (mb_state:heater_lock):
 *   - set when the heater fault or the stuck heater is declared;
 *   - after a restart that resumes, its alarms are declared again at once;
 *   - lifted only by a start-up test of the heater that passes on a cold
 *     start. A cold start whose test does not pass, or cannot be done,
 *     declares its alarms again: the unit has not shown that the heater is
 *     well.
 * While it is set the control orders no heat, whatever the alarms say. The
 * stuck heater also keeps the common enable of the actuators open, as it did
 * before the restart: with its switch failed short, the enable is all that
 * stops the heater. Not while a cold start is running its tests, which need
 * the enable: the detector of the stuck heater watches those.
 *
 * A restart by brownout is a cold start too, but nobody switched the unit off
 * and on, and a heater stuck on is itself a reason for the supply to fall:
 * with the stuck heater kept, such a start runs no test and holds the enable
 * open, as a restart that resumes (heaterLockColdStart(), review of
 * 2026-12-26). Else every brownout closed the enable over a heater that
 * cannot be switched off, for the 2.5 s its detector needs, and a supply that
 * fell again within them repeated it without end and without its alarm.
 *
 * Pure logic: the caller reads and writes the stored byte.
 */
#pragma once

#include <cstdint>

#include "alarm_ids.h"

inline constexpr uint8_t kHeaterLockFault = 1u << 0; // ALARM_HEATER_FAULT
inline constexpr uint8_t kHeaterLockStuck = 1u << 1; // ALARM_HEATER_STUCK_ON
inline constexpr uint8_t kHeaterLockAll   = kHeaterLockFault | kHeaterLockStuck;

// The bit an alarm sets, 0 for an alarm that sets none. The fault of the
// current sensor (ALARM_HEATER_SENSOR_FAULT) is not one: it goes by itself
// when the sensor answers again (finding PRB-41).
inline uint8_t heaterLockBitOf(AlarmId id)
{
  switch (id) {
    case ALARM_HEATER_FAULT:
      return kHeaterLockFault;
    case ALARM_HEATER_STUCK_ON:
      return kHeaterLockStuck;
    default:
      return 0;
  }
}

// Whether a start that would be a cold one (power-on or brownout) runs the
// start-up tests, given the stored lock. Only a power-on does with the stuck
// heater kept: see above.
inline bool heaterLockColdStart(uint8_t stored, bool cold_start, bool brownout)
{
  return cold_start && !(brownout && (stored & kHeaterLockStuck) != 0);
}

class HeaterLock {
 public:
  // At start-up: the stored byte, and whether this is a cold start (the
  // start-up tests follow) or one that resumes.
  void begin(uint8_t stored, bool cold_start)
  {
    bits_          = stored & kHeaterLockAll;
    dirty_         = (stored != bits_); // bits that mean nothing are cleared
    proof_pending_ = cold_start && bits_ != 0;
    to_declare_    = (!cold_start) ? alarmsOf(bits_) : 0u;
  }

  // Set: the control may not order heat.
  bool active() const { return bits_ != 0; }
  uint8_t bits() const { return bits_; }
  // The common enable of the actuators may not go up.
  bool holdsEnable() const { return (bits_ & kHeaterLockStuck) != 0 && !proof_pending_; }

  // One of the alarms of the heater was declared in this session.
  void onAlarm(AlarmId id)
  {
    const uint8_t bit = heaterLockBitOf(id);
    if (bit != 0 && (bits_ & bit) == 0) {
      bits_ |= bit;
      dirty_ = true;
    }
  }

  // The start-up test of the heater of a cold start ended (`passed`), or
  // could not be done or was not reached (`passed` false).
  void onColdTestEnded(bool passed)
  {
    if (passed) {
      if (bits_ != 0) {
        bits_  = 0;
        dirty_ = true;
      }
    } else if (proof_pending_) {
      to_declare_ |= alarmsOf(bits_);
    }
    proof_pending_ = false;
  }

  // Alarms to declare now (a bit for each AlarmId), handed over once.
  uint32_t takeAlarmsToDeclare()
  {
    const uint32_t mask = to_declare_;
    to_declare_         = 0;
    return mask;
  }

  // The bench lifts it (actuator_bench.h, `lockclear`): the debug build only.
  // The alarms already declared stay until the unit restarts.
  void clearFromBench()
  {
    if (bits_ != 0) {
      bits_  = 0;
      dirty_ = true;
    }
    proof_pending_ = false;
    to_declare_    = 0;
  }

  // The stored byte is not bits() yet. stored() once it has been handed to
  // whoever writes it.
  bool dirty() const { return dirty_; }
  void stored() { dirty_ = false; }

 private:
  static uint32_t alarmsOf(uint8_t bits)
  {
    return ((bits & kHeaterLockFault) ? (1u << ALARM_HEATER_FAULT) : 0u) |
           ((bits & kHeaterLockStuck) ? (1u << ALARM_HEATER_STUCK_ON) : 0u);
  }

  uint8_t bits_        = 0;
  bool dirty_          = false;
  bool proof_pending_  = false;
  uint32_t to_declare_ = 0;
};
