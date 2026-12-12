/*
 * The actuators of the motherBoard (block B of E1.2).
 *
 * ONE task, the control task, owns every actuator output and the common
 * enable ACTUATORS_EN. Every 10 ms it reads the tachometer, decides and
 * writes the outputs. Nobody else writes them.
 *
 * Steps B1 and B2: the fan and the heater. The phototherapy lamp hangs from
 * the same enable and has no control yet (B4), so before raising
 * ACTUATORS_EN, and for as long as it is high, the task checks that its pin
 * reads low. It checks the same of the heater pin whenever the duty written
 * to the heater is 0. If either check fails the enable is refused
 * (`interlock`) and everything is off.
 *
 * The fan runs while the display orders a control or the phototherapy on, or
 * while the bench orders it (actuator_bench.h, POST /debug/act).
 *
 * The heater (heater_control.h) regulates while the display has the
 * temperature control on. Its duty only reaches the pin while the common
 * enable is up (so with the fan ordered on), the alarm task is running and
 * no alarm cuts the heater. The bench can order a fixed duty for a short
 * time, under the same conditions.
 *
 * On a cold start (not after a reset that resumes) the task first runs the
 * start-up test of the fan (fan_selftest.h): it checks the current of the
 * fan, finds out whether the unit has a tachometer and stores it, and tells
 * the alarm system what it found. If the fan passed, the start-up test of
 * the heater follows with the fan running (heater_selftest.h): a heater that
 * takes too little or too much current declares the heater fault. The bench
 * can ask for either test again.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "fan_control.h"
#include "fan_selftest.h"
#include "heater_control.h"
#include "heater_selftest.h"
#include "system/stored_settings.h"

struct ActuatorsStatus {
  bool running;
  bool pwm_ready;
  bool enable;    // level written to ACTUATORS_EN
  bool interlock; // the enable is refused: heater pin (at duty 0) or lamp pin not low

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

  bool heater_pwm_ready;
  HeaterOutputs heater;         // last decision of the heater control
  uint32_t heater_written;      // duty really written to the heater
  uint8_t heater_supply;        // HeaterSupply: what the unit is fed from
  uint32_t heater_cap;          // top duty that supply allows
  uint32_t bench_heat;          // duty ordered by the bench, 0 if none
  uint32_t bench_heat_left_ms;
  HeaterTestPhase heater_test_phase; // of the start-up test of the heater
  HeaterTestReport heater_test;      // its last result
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