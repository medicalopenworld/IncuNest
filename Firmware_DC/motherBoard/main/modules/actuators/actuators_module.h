/*
 * The actuators of the motherBoard (block B of E1.2).
 *
 * ONE task, the control task, owns every actuator output and the common
 * enable ACTUATORS_EN. Every 10 ms it reads the tachometer, decides and
 * writes the outputs. Nobody else writes them.
 *
 * Step B1: the fan only. The heater and the phototherapy lamp hang from the
 * same enable and have no control yet, so before raising ACTUATORS_EN, and
 * for as long as it is high, the task checks that their pins read low. If
 * either does not, the enable is refused (`interlock`).
 *
 * The fan runs while the display orders a control or the phototherapy on, or
 * while the bench orders it (actuator_bench.h, POST /debug/act).
 *
 * On a cold start (not after a reset that resumes) the task first runs the
 * start-up test of the fan (fan_selftest.h): it checks the current of the
 * fan, finds out whether the unit has a tachometer and stores it, and tells
 * the alarm system what it found. The bench can ask for the test again.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "fan_control.h"
#include "fan_selftest.h"
#include "system/stored_settings.h"

struct ActuatorsStatus {
  bool running;
  bool pwm_ready;
  bool enable;    // level written to ACTUATORS_EN
  bool interlock; // the enable is refused: heater or lamp pin not low

  FanSetup fan_setup; // in force: stored, or changed by the bench
  FanOutputs fan;     // last decision of the fan control
  uint32_t supply_written; // duties really written: 0 with the enable down, and
  uint32_t ctl_written;    // those of the start-up test while it runs
  float fan_rpm;      // 0 when stopped or no edges for 1 s
  uint32_t fan_glitches;

  bool unit_orders_fan;   // the display has a control or the phototherapy on
  bool bench;             // an order of the bench is in force
  uint32_t bench_left_ms;

  FanTestPhase test_phase; // of the start-up test of the fan
  FanTestReport test;      // its last result (done == false: it has not run)
};

// Sets up the outputs (all off) and starts the control task. Call once, after
// initGPIO(), sensorsStart() and CommunicationHost_Init(). `restore_state`:
// the board comes from a reset that resumes, so the start-up test is skipped
// (as actuatorsTest() of the current firmware).
void actuatorsStart(const DeviceSettings &settings, bool restore_state);

ActuatorsStatus actuatorsStatus(void);

// Bench: text of actuator_bench.h ("fan=on for=60"). false if it is not
// understood, and then nothing of it is applied.
bool actuatorsBenchCommand(const char *text);

// JSON object for /debug/state. Returns the length written, 0 if it does not fit.
size_t actuatorsJson(char *buf, size_t len);