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
 *   heat=60           the heater at a fixed duty, 1..255, with the fan on.
 *                     heat=0 or heat=off ends it
 *   heattest          runs the start-up test of the heater now
 *                     (heater_selftest.h), with the fan on; refused by the
 *                     control task while the heater is in use
 *   stucktest         as if the heater had just been found taking current
 *                     while ordered off (heater_stuck.h, finding PRB-86): the
 *                     unit opens the common enable of its actuators and
 *                     raises the alarm, until it is switched off and on. To
 *                     see on the bench what follows, with no heat at all.
 *                     It is stored as the real one (heater_lock.h): the
 *                     alarm is back after a restart by software
 *   lockclear         lifts the stored lock of the heater (heater_lock.h,
 *                     findings PRB-42 and PRB-88), which in the product only a
 *                     start-up test passed on a cold start lifts. For the
 *                     bench to come back from `stucktest` without cutting
 *                     its supply. The alarms stay until the next restart
 *   hum=on            the humidifier on, with the fan on. hum=off ends it
 *   lamp=25           the phototherapy lamp at a fixed duty, 1..255, with the
 *                     fan on. lamp=0 or lamp=off ends it
 *
 * Every order ends by itself: when the time is over the fan follows the unit
 * again with what it has stored. A new text restarts the time for all the
 * orders in force. There is no order to hold the fan off: that would be a way
 * to heat without air.
 *
 * The heater order keeps its own, shorter time: 10 s unless the same text
 * gives `for=`, and never more than 120 s. Only a new `heat=` renews it. While
 * it is in force the fan is ordered on. The control task still applies the
 * alarm cut and the stored lock of the heater (heater_lock.h) to it; the supply cap and the current ramp do not apply (it is an
 * open-loop order, for the bench to see what the heater takes at each duty).
 *
 * The humidifier order keeps its own time too: 5 s unless the same text gives
 * `for=`, and never more than 60 s. Only a new `hum=` renews it. While it is
 * in force the fan is ordered on. The control task applies to it the alarm cut
 * and the overload of its connector. Short on purpose: nothing tells the unit
 * whether there is water, and a piezo element run dry may be damaged.
 *
 * The lamp order keeps its own time as well: 5 s unless the same text gives
 * `for=`, and never more than 60 s. Only a new `lamp=` renews it. While it is
 * in force the fan is ordered on. It is an open-loop order (the intensity loop
 * does not run): the control task applies to it the alarm cut and ends it
 * above a current limit.
 */
#pragma once

#include <cstdint>

#include "fan_control.h"

inline constexpr uint32_t kActuatorBenchDefaultMs = 10u * 60u * 1000u;
inline constexpr uint32_t kActuatorBenchMaxMs     = 60u * 60u * 1000u;
inline constexpr uint32_t kHeaterBenchDefaultMs   = 10u * 1000u;
inline constexpr uint32_t kHeaterBenchMaxMs       = 120u * 1000u;
inline constexpr uint32_t kHeaterBenchMaxDuty     = 255;
inline constexpr uint32_t kHumidifierBenchDefaultMs = 5u * 1000u;
inline constexpr uint32_t kHumidifierBenchMaxMs     = 60u * 1000u;
inline constexpr uint32_t kLampBenchDefaultMs       = 5u * 1000u;
inline constexpr uint32_t kLampBenchMaxMs           = 60u * 1000u;
inline constexpr uint32_t kLampBenchMaxDuty         = 255;
// The order of the lamp ends above this current. The intensity loop holds
// 0.45 A; nothing in the board limits the current of the lamp by itself.
inline constexpr float kLampBenchMaxA               = 0.60f;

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
  bool heattest;    // one shot, as selftest
  bool stucktest;   // one shot, as selftest
  bool lockclear;   // one shot, as selftest
  bool has_heat;
  uint32_t heat_duty; // 0: off
  bool has_hum;
  bool hum_on;
  bool has_lamp;
  uint32_t lamp_duty; // 0: off
  bool has_for;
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

  // The heater, humidifier and lamp orders bring the fan with them.
  bool fanOn() const { return fan_on_ || heat_duty_ != 0 || hum_on_ || lamp_duty_ != 0; }
  // `stored` with the orders in force applied.
  FanSetup setup(const FanSetup &stored) const;
  uint32_t leftMs(uint32_t now_ms) const;

  uint32_t heatDuty() const { return heat_duty_; } // 0: no heater order
  uint32_t heatLeftMs(uint32_t now_ms) const;
  // Ends the heater order at once (current above the limit); the rest stays.
  void stopHeat(void) { heat_duty_ = 0; }

  bool humOn() const { return hum_on_; }
  uint32_t humLeftMs(uint32_t now_ms) const;
  // Ends the humidifier order at once (overload of its connector).
  void stopHum(void) { hum_on_ = false; }

  uint32_t lampDuty() const { return lamp_duty_; } // 0: no lamp order
  uint32_t lampLeftMs(uint32_t now_ms) const;
  // Ends the lamp order at once (current above the limit).
  void stopLamp(void) { lamp_duty_ = 0; }

 private:
  bool inForce() const;
  void clearGeneral(void);

  uint32_t heat_duty_     = 0;
  uint32_t heat_since_ms_ = 0;
  uint32_t heat_last_ms_  = 0;
  bool hum_on_            = false;
  uint32_t hum_since_ms_  = 0;
  uint32_t hum_last_ms_   = 0;
  uint32_t lamp_duty_     = 0;
  uint32_t lamp_since_ms_ = 0;
  uint32_t lamp_last_ms_  = 0;
  bool fan_on_      = false;
  BenchChoice loop_ = BenchChoice::Stored;
  BenchChoice tach_ = BenchChoice::Stored;
  uint32_t ctl_pwm_ = 0;
  uint32_t since_ms_ = 0;
  uint32_t last_ms_  = 0;
};
