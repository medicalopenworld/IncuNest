/*
 * The alarm system of the motherBoard as one object with ONE owner.
 *
 * alarm_machine, alarm_test and alarm_history (incunest_dc_logic) keep their
 * state in globals without any lock. In the current firmware four tasks write
 * them (finding PRB-40). Here only the task that owns the AlarmEngine may call
 * it: the others hand it their requests (silence, reset, test...) through a
 * queue, and read the AlarmOutputs it publishes.
 *
 * Each cycle follows securityCheck() of the current firmware: detectors,
 * forced conditions of the bench, timers of the machine and of the alarm
 * test, changes (for the display and the history) and sound.
 */
#pragma once

#include <cstdint>

#include "alarm_buzzer.h"
#include "alarm_detectors.h"
#include "alarm_ids.h"

struct AlarmEvent {
  AlarmId id;
  bool active;
};

struct AlarmOutputs {
  // Signals, one bit per AlarmId.
  uint32_t bitmask;  // being signalled (pending, active, silenced)
  uint32_t silenced; // audio paused by the operator
  uint32_t latched;  // waiting for a manual reset
  int count;
  bool any_silenceable;
  uint32_t silence_left_ms; // of the pause that ends first, 0 if none
  uint8_t test_priority;    // phase of the alarm test, ALARM_TEST_IDLE if none

  // Cut-offs the conditions PRESENT call for. Step A5 only publishes them:
  // the actuators arrive in block B.
  // alarm_cuts_heater() of a present condition, and whenever the fan is cut
  // (PRB-01: the current firmware leaves the heater on with the fan cut).
  bool heater_must_cut;
  // undervoltage, or heater fault on a unit without tachometer: there is no
  // way to check that fan (ongoingFanCriticalAlarm() of the current firmware).
  // And a heater that takes current while ordered off (finding PRB-86): the
  // actuators have opened their common enable, so the fan is stopped already.
  bool fan_must_cut;
  // The humidifier: off while the fan failure is signalled or a thermal
  // cut-out is present (not merely latched), and whenever the fan is cut. Without air moving the mist stays
  // where it comes out. The current firmware stops the humidifier with no
  // alarm at all (finding PRB-05); which alarms do here is a proposal still to
  // be decided.
  bool humidifier_must_cut;
  // The phototherapy lamp: the same rule as the humidifier (decided on
  // 2026-12-13). It is a load to shed with undervoltage, and it is not left
  // lit over a cabin whose fan has failed or that is in a thermal cut-out. It
  // comes back by itself when the condition goes. The current firmware stops the
  // lamp with no alarm at all (finding PRB-70).
  bool lamp_must_cut;
  // heater fault, fan failure, undervoltage or heater stuck on signalled
  bool blocks_control_start;

  // Sound.
  bool audio_required;
  AlarmPriority audible_priority;
  uint32_t buzzer_duty; // 0..peak given to cycle()

  // Conditions that started or stopped being signalled in this cycle, in id
  // order; already written to alarm_history. history_dirty: store its blob.
  AlarmEvent events[ALARM_COUNT];
  int event_count;
  bool history_dirty;
};

class AlarmEngine {
 public:
  // Empties the machine and the alarm test. The history is NOT touched: the
  // caller restores it from storage before or after.
  void init();

  // One cycle. `now_epoch` is the UTC time for the history, 0 if unknown.
  AlarmOutputs cycle(const AlarmInputs &in, uint32_t now_ms, uint32_t now_epoch,
                     uint32_t buzzer_peak);

  // --- Requests of the operator (from the display) ---------------------------
  // Pause (on) or resume (off) the audio of one condition for
  // ALARM_AUDIO_PAUSE_MS. Returns the state of the condition afterwards.
  int silence(AlarmId id, bool on, uint32_t now_ms);
  // The mute bit of the command line of the display: every active condition.
  void silenceAll(uint32_t now_ms);
  // Manual reset of latched alarms: one id, or all with ALARM_NONE. Returns
  // how many were reset; *refused, how many the machine refused.
  int resetLatched(AlarmId id, uint32_t now_ms, int *refused);
  // Alarm function test (201.12.3.105). Refused while any condition is being
  // signalled, or with a test already running.
  bool startTest(uint32_t now_ms);

  // --- Start-up tests ---------------------------------------------------------
  // What a start-up test of an actuator found (fan_selftest.h,
  // heater_selftest.h): the condition is declared present once, as
  // actuatorsTest() of the current firmware does, and from then on its own
  // check keeps it or withdraws it. The two of the heater have no check: the
  // heater fault latches, and its current monitor is not looked for again.
  // Only the conditions a start-up test can find are accepted; returns false
  // otherwise.
  bool declare(AlarmId id, uint32_t now_ms);

  // --- Bench ----------------------------------------------------------------
  // Declares a condition present whatever its detector says, until released.
  // Announcement delay, priority, latching and cut-offs stay those of
  // production. For conditions without a detector yet it is the only source.
  void force(AlarmId id, bool on);
  uint32_t forcedMask() const { return forced_; }


  AlarmDetectors &detectors() { return detectors_; }

 private:
  void publish(const AlarmInputs &in, uint32_t now_epoch, AlarmOutputs *out);

  AlarmDetectors detectors_;
  AlarmBuzzer buzzer_;
  uint32_t forced_        = 0;
  uint32_t release_       = 0; // forced conditions to withdraw in the next cycle
  uint32_t previous_mask_ = 0;
};
