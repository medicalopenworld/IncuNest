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
 * The fan runs when the bench orders it (actuator_bench.h, POST /debug/act).
 * Following the display (control or phototherapy on) is added once the fan
 * has been seen running on the bench.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "fan_control.h"
#include "system/stored_settings.h"

struct ActuatorsStatus {
  bool running;
  bool pwm_ready;
  bool enable;    // level written to ACTUATORS_EN
  bool interlock; // the enable is refused: heater or lamp pin not low

  FanSetup fan_setup; // in force: stored, or changed by the bench
  FanOutputs fan;     // last decision of the fan control
  float fan_rpm;      // 0 when stopped or no edges for 1 s
  uint32_t fan_glitches;

  bool bench;             // an order of the bench is in force
  uint32_t bench_left_ms;
};

// Sets up the outputs (all off) and starts the control task. Call once, after
// initGPIO() and sensorsStart().
void actuatorsStart(const DeviceSettings &settings);

ActuatorsStatus actuatorsStatus(void);

// Bench: text of actuator_bench.h ("fan=on for=60"). false if it is not
// understood, and then nothing of it is applied.
bool actuatorsBenchCommand(const char *text);

// JSON object for /debug/state. Returns the length written, 0 if it does not fit.
size_t actuatorsJson(char *buf, size_t len);