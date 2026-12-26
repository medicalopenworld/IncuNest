/*
 * The alarm system of the motherBoard (step A5 of E1.2).
 *
 * ONE task owns the alarm state (AlarmEngine, incunest_dc_alarms). Every 5 ms
 * it reads the last result of the sensors and of the link with the display,
 * runs one cycle of the engine and publishes the result. Nobody else touches
 * alarm_machine, alarm_test or alarm_history: the other tasks leave a request
 * in a queue (functions below) and read alarmsStatus().
 *
 * This task moves no actuator: it publishes what the alarms cut
 * (heater_must_cut, fan_must_cut, humidifier_must_cut) and the control task
 * applies it (modules/actuators; the fan from step B1, the heater from B2,
 * the humidifier from B3). The buzzer is
 * the one output this task drives (drivers/buzzer.h): the alarm signals, the
 * alarm test and the beep of a cold start.
 *
 * The history is kept in NVS with the namespace, key and format of the
 * current firmware (alm_hist / blob), written by a second, low-priority task
 * so that a flash write never holds the checks.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "alarm_engine.h"
#include "alarm_ids.h"
#include "modules/control/alarm_history.h"
#include "system/stored_settings.h"

struct AlarmsStatus {
  bool running;
  uint32_t bitmask;  // being signalled, one bit per AlarmId
  uint32_t silenced;
  uint32_t latched;
  uint32_t forced;   // declared by the bench
  int count;
  uint8_t state[ALARM_COUNT]; // AlarmState of each condition
  bool any_silenceable;
  uint32_t silence_left_ms;
  uint8_t test_priority; // ALARM_TEST_IDLE if no alarm test is running

  bool heater_must_cut;
  bool fan_must_cut;
  bool humidifier_must_cut;
  bool lamp_must_cut;
  bool blocks_control_start;

  bool audio_required;
  uint8_t audible_priority;
  uint32_t buzzer_duty; // what is written to the buzzer now (0 = silent)

  uint32_t window_left_ms; // of the stabilisation window
  uint32_t hum_window_left_ms; // of the window of the humidity control
  // The detector of the mains (block B5): armed once the mains have been
  // seen, and what it has confirmed.
  bool mains_seen;
  bool mains_absent;
  uint8_t mains_absent_streak;
  uint8_t mains_present_streak;
  bool simulated;          // the checks see at least one made-up measurement

  // Counts every change the display must be told at once (a request of the
  // operator that was carried out).
  uint32_t change_seq;
};

// Restores the history and starts the tasks. Call once, after sensorsStart()
// and CommunicationHost_Init(). restore_state: the unit resumes the therapy
// that was running (the stabilisation window starts closed, as today).
void alarmsStart(const DeviceSettings &settings, bool restore_state);

AlarmsStatus alarmsStatus(void);

// --- Requests: any task. false if the alarm task is not running or its queue
// is full; the request is carried out in the next cycle (5 ms). --------------
bool alarmsSilence(AlarmId id, bool on);
bool alarmsSilenceAll(void);
bool alarmsResetLatched(AlarmId id); // ALARM_NONE: every latched alarm
bool alarmsStartTest(void);
// The therapy has just been switched on: the stabilisation window starts.
bool alarmsStartStabilization(void);
// What a start-up test of an actuator found: the condition is declared present
// once (AlarmEngine::declare). false if the request could not be queued: the
// caller must ask again.
bool alarmsDeclare(AlarmId id);

// Conditions that started or stopped being signalled, in order, for the task
// that tells the display. false when there is none left. If alarmsEventsLost()
// returns true some were dropped (it clears the mark): tell every condition.
bool alarmsTakeEvent(AlarmEvent *event);
bool alarmsEventsLost(void);

// Copies the history (0 = most recent) into out; returns how many entries.
size_t alarmsHistory(AlarmHistoryEntry *out, size_t max);

// Bench: text of alarm_bench.h ("air=41.5 for=60", "force=12"...). false if it
// is not understood, and then nothing of it is applied.
bool alarmsBenchCommand(const char *text);

// JSON object for /debug/state. Returns the length written, 0 if it does not fit.
size_t alarmsJson(char *buf, size_t len);
