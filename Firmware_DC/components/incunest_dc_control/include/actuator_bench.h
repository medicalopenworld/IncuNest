/*
 * Bench orders for the actuators: a development aid, reachable only through
 * the bench network (CONFIG_INCUNEST_DC_BENCH_NET), never part of the product.
 *
 * Command text, words separated by spaces:
 *   fan=on            the fan is ordered on, as if a control were on
 *   fan=auto          the fan follows the unit again
 *   loop=open         the speed loop is not closed (fixed duty)
 *   loop=closed       the speed loop is closed even if the unit has it disabled
 *   loop=stored       as the unit has it stored
 *   ctl=140           open-loop duty of FAN_CTL, 1..255
 *   ctl=stored        the stored one
 *   tach=yes|no       the unit is taken to have (or not) a tachometer
 *   tach=stored       as the unit has it stored
 *   for=120           seconds the orders last (default 600, at most 3600)
 *   clear             everything back to the unit
 *   selftest          runs the start-up test of the fan now (fan_selftest.h);
 *                     refused by the control task while the fan is on
 *
 * Every order ends by itself: when the time is over the fan follows the unit
 * again with what it has stored. A new text restarts the time for all the
 * orders in force. There is no order to hold the fan off: once the heater
 * exists that would be a way to heat without air.
 */
#pragma once

#include <cstdint>

#include "fan_control.h"

inline constexpr uint32_t kActuatorBenchDefaultMs = 10u * 60u * 1000u;
inline constexpr uint32_t kActuatorBenchMaxMs     = 60u * 60u * 1000u;

enum class BenchChoice : uint8_t { Stored, No, Yes };

struct ActuatorBenchOrder {
  bool clear;
  bool selftest; // one shot: not an order "in force"
  bool has_fan;
  bool fan_on;
  bool has_loop;
  BenchChoice loop;
  bool has_tach;
  BenchChoice tach;
  bool has_ctl;
  uint32_t ctl_pwm; // 0: the stored one
  uint32_t last_ms;
};

// false if any word is not understood: nothing of a text with a mistake is
// applied.
bool actuatorBenchParse(const char *text, ActuatorBenchOrder *out);

class ActuatorBench {
 public:
  void apply(const ActuatorBenchOrder &order, uint32_t now_ms);

  // Forgets the orders whose time is over. Returns whether any is in force.
  bool update(uint32_t now_ms);

  bool fanOn() const { return fan_on_; }
  // `stored` with the orders in force applied.
  FanSetup setup(const FanSetup &stored) const;
  uint32_t leftMs(uint32_t now_ms) const;

 private:
  bool inForce() const;

  bool fan_on_      = false;
  BenchChoice loop_ = BenchChoice::Stored;
  BenchChoice tach_ = BenchChoice::Stored;
  uint32_t ctl_pwm_ = 0;
  uint32_t since_ms_ = 0;
  uint32_t last_ms_  = 0;
};
