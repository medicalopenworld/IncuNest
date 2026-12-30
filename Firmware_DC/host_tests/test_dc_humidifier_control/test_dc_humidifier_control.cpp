// The humidifier as pure logic (humidifier_control.h).
#include <cmath>

#include <unity.h>

#include "humidifier_control.h"

namespace {

constexpr uint32_t kTick = 10;    // period of the control task
constexpr uint32_t kT0   = 10000; // the control never starts at time 0

struct Rig {
  HumidifierControl hum;
  HumidifierInputs in = {};
  uint32_t t          = kT0;

  Rig()
  {
    in.control_on    = false;
    in.setpoint_pct  = 60.0;
    in.humidity_pct  = 30.0;
    in.reading_valid = true;
    in.must_cut      = false;
    in.usb_fault     = false;
  }

  HumidifierOutputs step(void)
  {
    const HumidifierOutputs out = hum.update(in, t);
    t += kTick;
    return out;
  }

  HumidifierOutputs run(uint32_t ms)
  {
    HumidifierOutputs out = {};
    for (const uint32_t end = t + ms; t != end;) {
      out = step();
    }
    return out;
  }

  // Milliseconds with the humidifier on during the next `ms`.
  uint32_t onTime(uint32_t ms)
  {
    uint32_t on = 0;
    for (const uint32_t end = t + ms; t != end;) {
      if (step().on) {
        on += kTick;
      }
    }
    return on;
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_control_off_is_off(void)
{
  Rig rig;
  const HumidifierOutputs out = rig.run(20000);
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_FALSE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(0, rig.onTime(20000));
}

void test_far_below_the_set_point_it_is_on_95_percent_of_every_window(void)
{
  Rig rig;
  rig.in.control_on = true;
  HumidifierOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(out.on);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, kHumidifierOutputMaxMs, out.pid_output_ms);
  rig.run(5000 - kTick); // the rest of the first window
  for (int window = 0; window < 3; ++window) {
    TEST_ASSERT_UINT32_WITHIN(20, 4750, rig.onTime(5000));
  }
}

void test_one_percent_below_gives_a_short_pulse_at_the_start_of_the_window(void)
{
  Rig rig;
  rig.in.humidity_pct = 59.0;
  rig.in.control_on   = true;
  // 200 ms per %RH, plus an integral term that grows 0.4 ms every 200 ms.
  const uint32_t on = rig.onTime(5000);
  TEST_ASSERT_UINT32_WITHIN(20, 205, on);
  const HumidifierOutputs out = rig.step();
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 210.4, out.pid_output_ms);
}

void test_above_the_band_it_never_goes_on(void)
{
  Rig rig;
  rig.in.humidity_pct = 66.0;
  rig.in.control_on   = true;
  TEST_ASSERT_EQUAL_UINT32(0, rig.onTime(30000));
  const HumidifierOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 0.0, out.pid_output_ms);
}

void test_an_output_of_zero_does_not_switch_it_on_at_the_start(void)
{
  Rig rig;
  rig.in.humidity_pct = 80.0;
  rig.in.control_on   = true;
  TEST_ASSERT_FALSE(rig.step().on);
}

void test_the_integral_gain_works_only_near_the_set_point(void)
{
  // Finding PRB-68, as the air loop of the heater. 20 %RH below the set point,
  // outside the band: the output is the proportional term alone, 200 ms per
  // %RH, and nothing builds up in two minutes. In the current firmware the
  // integral term fills up there.
  Rig rig;
  rig.in.humidity_pct = 40.0;
  rig.in.control_on   = true;
  HumidifierOutputs out = rig.run(120000);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 4000.0, out.pid_output_ms);

  // 2 %RH below, inside the band: 400 ms, and the integral term grows 0.8 ms
  // every 200 ms.
  rig.in.humidity_pct = 58.0;
  const double start = rig.run(1000).pid_output_ms;
  const double later = rig.run(10000).pid_output_ms;
  TEST_ASSERT_DOUBLE_WITHIN(2.0, 40.0, later - start);
  const double built = later - 400.0;
  TEST_ASSERT_TRUE(built > 40.0);

  // 6 %RH over, outside the band, for a minute: off, the gain is taken away
  // and what had built up stays (with the gain on it would be worked down,
  // 2.4 ms every 200 ms, to nothing).
  rig.in.humidity_pct = 66.0;
  out                 = rig.run(60000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 0.0, out.pid_output_ms);
  rig.in.humidity_pct = 60.0;
  out                 = rig.run(2000);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, built, out.pid_output_ms);
}

void test_the_output_seeds_the_next_start(void)
{
  // Reproduced as it is today.
  Rig rig;
  rig.in.control_on = true;
  rig.run(20000); // saturated
  rig.in.control_on = false;
  TEST_ASSERT_FALSE(rig.step().on);
  rig.in.humidity_pct = 61.0; // now just over the set point
  rig.in.control_on   = true;
  const HumidifierOutputs out = rig.run(1000);
  TEST_ASSERT_TRUE(out.pid_output_ms > 4000.0);
}

void test_without_a_reading_it_does_not_start_and_it_is_off(void)
{
  Rig rig;
  rig.in.reading_valid = false;
  rig.in.control_on    = true;
  HumidifierOutputs out = rig.run(10000);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_FALSE(out.on);

  rig.in.reading_valid = true;
  out                  = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_FALSE(out.no_reading);
  TEST_ASSERT_TRUE(out.on);
}

void test_a_reading_lost_while_regulating_switches_it_off_until_it_comes_back(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(12000);
  rig.in.reading_valid = false;
  // PRB-65: the current firmware writes 0 %RH here and goes to 95 %.
  rig.in.humidity_pct = 0.0;
  TEST_ASSERT_EQUAL_UINT32(0, rig.onTime(20000));
  HumidifierOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_TRUE(std::isfinite(out.pid_output_ms));

  rig.in.reading_valid = true;
  rig.in.humidity_pct  = 30.0;
  rig.run(5000);
  TEST_ASSERT_UINT32_WITHIN(20, 4750, rig.onTime(5000));
}

void test_what_is_not_a_number_is_no_reading(void)
{
  Rig rig;
  rig.in.control_on   = true;
  rig.in.humidity_pct = NAN;
  HumidifierOutputs out = rig.run(10000);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_FALSE(out.on);

  rig.in.humidity_pct = 30.0;
  rig.run(10000);
  rig.in.humidity_pct = NAN;
  out                 = rig.run(10000);
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_TRUE(std::isfinite(out.pid_output_ms));

  rig.in.humidity_pct = 30.0;
  rig.in.setpoint_pct = NAN;
  out                 = rig.run(10000);
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_TRUE(std::isfinite(out.pid_output_ms));
}

void test_an_alarm_cut_holds_it_off_and_it_comes_back(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(7000);
  rig.in.must_cut = true;
  TEST_ASSERT_EQUAL_UINT32(0, rig.onTime(20000));
  HumidifierOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(out.cut);

  rig.in.must_cut = false;
  rig.run(5000);
  TEST_ASSERT_UINT32_WITHIN(20, 4750, rig.onTime(5000));
  TEST_ASSERT_FALSE(rig.step().cut);
}

void test_an_overload_stops_it_until_the_control_is_switched_off_and_on(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(1000);
  rig.in.usb_fault      = true;
  HumidifierOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.trip_now);
  TEST_ASSERT_TRUE(out.tripped);
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_FALSE(out.regulating);

  // With the switch off the fault line goes back; the control stays stopped.
  rig.in.usb_fault = false;
  out              = rig.run(20000);
  TEST_ASSERT_FALSE(out.trip_now);
  TEST_ASSERT_TRUE(out.tripped);
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_FALSE(out.no_reading);

  rig.in.control_on = false;
  out               = rig.step();
  TEST_ASSERT_FALSE(out.tripped);
  TEST_ASSERT_FALSE(out.on);
  rig.in.control_on = true;
  out               = rig.step();
  TEST_ASSERT_FALSE(out.tripped);
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(out.on);
}

void test_the_fault_line_is_only_looked_at_while_it_is_on(void)
{
  Rig rig;
  rig.in.usb_fault = true; // control off
  HumidifierOutputs out = rig.run(5000);
  TEST_ASSERT_FALSE(out.tripped);

  rig.in.humidity_pct = 80.0; // control on, but nothing to add
  rig.in.control_on   = true;
  out                 = rig.run(10000);
  TEST_ASSERT_FALSE(out.tripped);
  TEST_ASSERT_TRUE(out.regulating);
}

void test_stopping_switches_it_off_at_once(void)
{
  Rig rig;
  rig.in.control_on = true;
  TEST_ASSERT_TRUE(rig.run(1000).on);
  rig.in.control_on     = false;
  const HumidifierOutputs out = rig.step();
  TEST_ASSERT_FALSE(out.on);
  TEST_ASSERT_FALSE(out.regulating);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_control_off_is_off);
  RUN_TEST(test_far_below_the_set_point_it_is_on_95_percent_of_every_window);
  RUN_TEST(test_one_percent_below_gives_a_short_pulse_at_the_start_of_the_window);
  RUN_TEST(test_above_the_band_it_never_goes_on);
  RUN_TEST(test_an_output_of_zero_does_not_switch_it_on_at_the_start);
  RUN_TEST(test_the_integral_gain_works_only_near_the_set_point);
  RUN_TEST(test_the_output_seeds_the_next_start);
  RUN_TEST(test_without_a_reading_it_does_not_start_and_it_is_off);
  RUN_TEST(test_a_reading_lost_while_regulating_switches_it_off_until_it_comes_back);
  RUN_TEST(test_what_is_not_a_number_is_no_reading);
  RUN_TEST(test_an_alarm_cut_holds_it_off_and_it_comes_back);
  RUN_TEST(test_an_overload_stops_it_until_the_control_is_switched_off_and_on);
  RUN_TEST(test_the_fault_line_is_only_looked_at_while_it_is_on);
  RUN_TEST(test_stopping_switches_it_off_at_once);
  return UNITY_END();
}