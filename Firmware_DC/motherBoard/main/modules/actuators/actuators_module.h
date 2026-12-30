/*
 * The actuators of the motherBoard (block B of E1.2).
 *
 * ONE task, the control task, owns every actuator output and the common
 * enable ACTUATORS_EN. Every 10 ms it reads the tachometer, decides and
 * writes the outputs. Nobody else writes them.
 *
 * Steps B1 and B2: the fan and the heater. The heater and the phototherapy
 * lamp hang from the same enable as the fan, so before raising ACTUATORS_EN,
 * and for as long as it is high, the task checks that the pin of each reads
 * low whenever the duty written to it is 0. If either check fails the enable
 * is refused (`interlock`) and everything is off.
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
 *
 * Step B3: the humidifier (humidifier_control.h), a supply switch that is on
 * or off (USB_EN). It regulates while the display has the humidity control
 * on. It is only switched on with the common enable up since the cycle before
 * (so with the fan ordered on), the alarm task running and no alarm stopping
 * it, and never during the start-up test of the fan. The overload line of its
 * connector (USB_FAULT) stops it. The bench can order it on for a few
 * seconds, under the same conditions. Its start-up test of the current
 * firmware (100 ms on at every cold start) is not done here yet.
 *
 * Step B4: the phototherapy lamp (phototherapy_control.h), a PWM that a loop
 * moves to hold 0.45 A through the lamp. It is lit while the display orders
 * the phototherapy on, and only with the common enable up since the cycle
 * before (so with the fan ordered on), the alarm task running and no alarm
 * stopping it (the same alarms as the humidifier), and never during the
 * start-up test of the fan. A lamp that is lit and takes no current declares
 * the lamp fault through the alarm task, which does not switch it off. The
 * PWM that gives the target is stored, to start the next session from it.
 * The bench can order a fixed duty for a few seconds, under the same
 * conditions and below a current limit. The lamp is NOT lit at start-up: the
 * start-up test of the current firmware (10 % for some seconds, with the
 * heater at full power) is not done here.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "fan_control.h"
#include "fan_selftest.h"
#include "heater_control.h"
#include "heater_selftest.h"
#include "humidifier_control.h"
#include "phototherapy_control.h"
#include "system/stored_settings.h"

struct ActuatorsStatus {
  bool running;
  bool pwm_ready;
  bool enable;    // level written to ACTUATORS_EN
  bool interlock; // the enable is refused: heater pin or lamp pin not low at duty 0
  // The heater took current while ordered off (heater_stuck.h, finding PRB-86):
  // the enable is refused until the unit is switched off and on.
  bool heater_stuck;
  float heater_stuck_a; // the total current that gave it away; 0 from the bench
  // Faults of the heater kept for the next restart (heater_lock.h, findings
  // PRB-42 and PRB-88): bit 0 the heater fault, bit 1 the stuck heater.
  uint8_t heater_lock;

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
  bool heater_test_owed;             // the cold start has not had its verdict yet (PRB-125)

  HumidifierOutputs humidifier;   // last decision of the humidity control
  bool humidifier_written;        // level written to its supply switch
  bool usb_fault;                 // the overload line of its connector is active
  bool bench_hum;                 // the bench orders it on
  uint32_t bench_hum_left_ms;
  uint32_t humidifier_switch_ons; // since start-up

  bool lamp_pwm_ready;
  bool lamp_ordered;            // the display orders the phototherapy on
  PhototherapyOutputs lamp;     // last decision of the control of the lamp
  bool lamp_fault;              // no current when lit, or ordered with its output not usable
  uint32_t lamp_written;        // duty really written to the lamp
  uint32_t bench_lamp;          // duty ordered by the bench, 0 if none
  uint32_t bench_lamp_left_ms;
  uint32_t lamp_seeds_stored;   // since start-up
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

// Bench only: the control task stops feeding the task watchdog, which must
// then restart the board within 5 s (CONFIG_ESP_TASK_WDT_PANIC). Refused
// (false) while the actuators are enabled: a control task stuck with the
// heater on is the case the watchdog is there for, not one to cause.
bool actuatorsBenchStall(void);

// JSON object for /debug/state. Returns the length written, 0 if it does not fit.
size_t actuatorsJson(char *buf, size_t len);