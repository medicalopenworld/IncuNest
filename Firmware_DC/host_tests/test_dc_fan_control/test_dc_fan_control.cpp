// The fan as pure logic (fan_control.h) and the bench orders of the actuators
// (actuator_bench.h).
#include <unity.h>

#include "actuator_bench.h"
#include "fan_control.h"

namespace {

constexpr uint32_t kTick = 10; // period of the control task

FanSetup storedSetup(void)
{
  FanSetup s     = {};
  s.has_feedback = true;
  s.pid_enabled  = true;
  s.ctl_pwm      = 130;
  s.supply_pwm   = 255;
  return s;
}

FanInputs inputs(bool commanded, double rpm, bool must_cut = false)
{
  FanInputs in = {};
  in.commanded = commanded;
  in.must_cut  = must_cut;
  in.rpm       = rpm;
  return in;
}

// A fan that answers to the duty with a first-order lag: `gain` rpm per count
// of duty, time constant 0.5 s. Enough to see the loop settle.
struct Plant {
  double gain;
  double rpm = 0.0;
  void step(uint32_t duty, bool powered)
  {
    const double target = powered ? gain * static_cast<double>(duty) : 0.0;
    rpm += (target - rpm) * (static_cast<double>(kTick) / 500.0);
  }
};

// Runs fan and plant from `*t` for `ms`; returns the last outputs.
FanOutputs run(FanControl &fan, Plant &plant, const FanSetup &setup, uint32_t *t, uint32_t ms,
               bool commanded = true, bool must_cut = false)
{
  FanOutputs out = {};
  for (uint32_t end = *t + ms; *t < end; *t += kTick) {
    out = fan.update(setup, inputs(commanded, plant.rpm, must_cut), *t);
    plant.step(out.ctl_duty, commanded); // J5: powered whenever it is ordered
  }
  return out;
}

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_off_writes_nothing(void)
{
  FanControl fan;
  for (uint32_t t = 0; t < 20000; t += kTick) {
    const FanOutputs o = fan.update(storedSetup(), inputs(false, 0.0), t);
    TEST_ASSERT_FALSE(o.commanded);
    TEST_ASSERT_FALSE(o.energised);
    TEST_ASSERT_EQUAL_UINT32(0, o.supply_duty);
    TEST_ASSERT_EQUAL_UINT32(0, o.ctl_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
}

void test_without_tachometer_fixed_duty_for_ever(void)
{
  FanControl fan;
  FanSetup setup     = storedSetup();
  setup.has_feedback = false;
  for (uint32_t t = 0; t < 60000; t += kTick) {
    const FanOutputs o = fan.update(setup, inputs(true, 0.0), t);
    TEST_ASSERT_TRUE(o.energised);
    TEST_ASSERT_EQUAL_UINT32(255, o.supply_duty);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
}

void test_loop_disabled_fixed_duty(void)
{
  FanControl fan;
  FanSetup setup    = storedSetup();
  setup.pid_enabled = false;
  for (uint32_t t = 0; t < 60000; t += kTick) {
    const FanOutputs o = fan.update(setup, inputs(true, 2000.0), t);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
}

void test_open_loop_during_the_spin_up_then_the_loop_takes_over(void)
{
  FanControl fan;
  const FanSetup setup = storedSetup();
  // Speed far from the target all along: an open loop does not react to it.
  for (uint32_t t = 1000; t < 1000 + kFanSpinupGraceMs; t += kTick) {
    const FanOutputs o = fan.update(setup, inputs(true, 1000.0), t);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
  // At 6 s the loop closes from the duty the fan is running at: no jump yet.
  FanOutputs o = fan.update(setup, inputs(true, 3500.0), 1000 + kFanSpinupGraceMs);
  TEST_ASSERT_TRUE(o.loop_closed);
  TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
  TEST_ASSERT_EQUAL_DOUBLE(130.0, o.pid_output);
  // Next pass, first step of the loop: 130 + 0.01*500 + 0.03*500 = 150.
  o = fan.update(setup, inputs(true, 3500.0), 1000 + kFanSpinupGraceMs + kTick);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 150.0, o.pid_output);
  TEST_ASSERT_EQUAL_UINT32(150, o.ctl_duty);
  // And then one step every 200 ms, not every pass.
  o = fan.update(setup, inputs(true, 3500.0), 1000 + kFanSpinupGraceMs + 2 * kTick);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 150.0, o.pid_output);
  o = fan.update(setup, inputs(true, 3500.0), 1000 + kFanSpinupGraceMs + kTick + 200);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 155.0, o.pid_output); // integral 140, plus 15
}

void test_duty_is_truncated_not_rounded(void)
{
  FanControl fan;
  const FanSetup setup = storedSetup();
  uint32_t t           = 0;
  for (; t <= kFanSpinupGraceMs; t += kTick) {
    fan.update(setup, inputs(true, 4000.0), t);
  }
  // error 49: 130 + 0.01*49 + 0.03*49 = 131.96
  const FanOutputs o = fan.update(setup, inputs(true, 3951.0), t);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 131.96, o.pid_output);
  TEST_ASSERT_EQUAL_UINT32(131, o.ctl_duty);
}

void test_loop_settles_on_the_target(void)
{
  // Three fans of different strength: working duty 133, 160 and 200.
  const double gains[] = {30.0, 25.0, 20.0};
  for (double gain : gains) {
    FanControl fan;
    Plant plant{gain};
    uint32_t t = 0;
    run(fan, plant, storedSetup(), &t, 60000);
    TEST_ASSERT_DOUBLE_WITHIN(60.0, kFanTargetRpm, plant.rpm);
    // Never out of the limits of the loop, and no wild swing on the way.
    for (int i = 0; i < 2000; ++i) {
      const FanOutputs o = run(fan, plant, storedSetup(), &t, kTick);
      TEST_ASSERT_TRUE(o.loop_closed);
      TEST_ASSERT_TRUE(o.ctl_duty >= kFanPidMinDuty && o.ctl_duty <= kFanPwmMax);
      TEST_ASSERT_DOUBLE_WITHIN(150.0, kFanTargetRpm, plant.rpm);
    }
  }
}

void test_floor_of_the_duty_with_an_absurd_speed(void)
{
  FanControl fan;
  const FanSetup setup = storedSetup();
  FanOutputs o         = {};
  for (uint32_t t = 0; t < 60000; t += kTick) {
    o = fan.update(setup, inputs(true, 10000.0), t); // a tachometer gone mad
  }
  TEST_ASSERT_TRUE(o.loop_closed);
  TEST_ASSERT_EQUAL_UINT32(kFanPidMinDuty, o.ctl_duty);
}

void test_blocked_fan_saturates_at_full_duty(void)
{
  FanControl fan;
  const FanSetup setup = storedSetup();
  FanOutputs o         = {};
  for (uint32_t t = 0; t < 120000; t += kTick) {
    o = fan.update(setup, inputs(true, 3200.0), t); // cannot reach the target
  }
  TEST_ASSERT_EQUAL_UINT32(kFanPwmMax, o.ctl_duty);
  TEST_ASSERT_EQUAL_DOUBLE(255.0, o.pid_output);
}

void test_order_off_stops_at_once_and_a_new_start_spins_up_again(void)
{
  FanControl fan;
  Plant plant{30.0};
  uint32_t t = 0;
  run(fan, plant, storedSetup(), &t, 20000);
  FanOutputs o = fan.update(storedSetup(), inputs(false, plant.rpm), t);
  TEST_ASSERT_FALSE(o.commanded);
  TEST_ASSERT_EQUAL_UINT32(0, o.ctl_duty);
  TEST_ASSERT_EQUAL_UINT32(0, o.supply_duty);
  TEST_ASSERT_FALSE(o.loop_closed);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, o.pid_output);
  t += 5000;
  // On again: open loop at the stored duty for the whole grace, counted anew.
  for (uint32_t end = t + kFanSpinupGraceMs; t < end; t += kTick) {
    o = fan.update(storedSetup(), inputs(true, 500.0), t);
    TEST_ASSERT_FALSE(o.loop_closed);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
  }
  o = fan.update(storedSetup(), inputs(true, 4000.0), t);
  TEST_ASSERT_TRUE(o.loop_closed);
}

void test_alarm_cut_during_the_spin_up(void)
{
  FanControl fan;
  const FanSetup setup = storedSetup();
  uint32_t t           = 0;
  FanOutputs o         = {};
  for (; t < 3000; t += kTick) {
    o = fan.update(setup, inputs(true, 2000.0), t);
  }
  // Cut: the supply output goes to 0; FAN_CTL stays at the stored duty (as the
  // current firmware, finding PRB-47) and the fan no longer counts as energised.
  for (; t < 20000; t += kTick) {
    o = fan.update(setup, inputs(true, 2000.0, true), t);
    TEST_ASSERT_TRUE(o.commanded);
    TEST_ASSERT_FALSE(o.energised);
    TEST_ASSERT_EQUAL_UINT32(0, o.supply_duty);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
  // The cut ends: a whole new spin-up before the loop closes.
  for (uint32_t end = t + kFanSpinupGraceMs; t < end; t += kTick) {
    o = fan.update(setup, inputs(true, 2000.0), t);
    TEST_ASSERT_TRUE(o.energised);
    TEST_ASSERT_EQUAL_UINT32(255, o.supply_duty);
    TEST_ASSERT_FALSE(o.loop_closed);
  }
  o = fan.update(setup, inputs(true, 4000.0), t);
  TEST_ASSERT_TRUE(o.loop_closed);
}

void test_alarm_cut_with_the_loop_closed_freezes_the_duty(void)
{
  FanControl fan;
  Plant plant{25.0};
  uint32_t t   = 0;
  FanOutputs o = run(fan, plant, storedSetup(), &t, 30000);
  const uint32_t duty_before = o.ctl_duty;
  TEST_ASSERT_TRUE(o.loop_closed);
  // Cut with a speed that would make the loop move: it does not.
  for (uint32_t end = t + 10000; t < end; t += kTick) {
    o = fan.update(storedSetup(), inputs(true, 1000.0, true), t);
    TEST_ASSERT_FALSE(o.energised);
    TEST_ASSERT_EQUAL_UINT32(0, o.supply_duty);
    TEST_ASSERT_EQUAL_UINT32(duty_before, o.ctl_duty);
    TEST_ASSERT_TRUE(o.loop_closed);
  }
  // The cut ends: the loop goes on at once, with no second spin-up (as the
  // current firmware).
  o = fan.update(storedSetup(), inputs(true, 1000.0), t);
  TEST_ASSERT_TRUE(o.energised);
  TEST_ASSERT_TRUE(o.loop_closed);
  TEST_ASSERT_TRUE(o.ctl_duty > duty_before);
}

void test_loop_disabled_while_running_and_enabled_again(void)
{
  FanControl fan;
  Plant plant{25.0}; // working duty 160
  uint32_t t   = 0;
  FanOutputs o = run(fan, plant, storedSetup(), &t, 30000);
  TEST_ASSERT_TRUE(o.loop_closed);
  FanSetup open    = storedSetup();
  open.pid_enabled = false;
  o = fan.update(open, inputs(true, plant.rpm), t);
  TEST_ASSERT_FALSE(o.loop_closed);
  TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
  t += kTick;
  // Enabled again: a spin-up at the stored duty, then the loop.
  for (uint32_t end = t + kFanSpinupGraceMs; t < end; t += kTick) {
    o = fan.update(storedSetup(), inputs(true, 3250.0), t);
    TEST_ASSERT_FALSE(o.loop_closed);
    TEST_ASSERT_EQUAL_UINT32(130, o.ctl_duty);
  }
  o = fan.update(storedSetup(), inputs(true, 3250.0), t);
  TEST_ASSERT_TRUE(o.loop_closed);
}

void test_stored_duties_are_the_ones_written(void)
{
  FanControl fan;
  FanSetup setup   = storedSetup();
  setup.ctl_pwm    = 90;
  setup.supply_pwm = 200;
  const FanOutputs o = fan.update(setup, inputs(true, 0.0), 0);
  TEST_ASSERT_EQUAL_UINT32(90, o.ctl_duty);
  TEST_ASSERT_EQUAL_UINT32(200, o.supply_duty);
}

// --- bench orders -------------------------------------------------------------

void test_bench_parse(void)
{
  ActuatorBenchOrder o = {};
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on", &o));
  TEST_ASSERT_TRUE(o.has_fan && o.fan_on);
  TEST_ASSERT_FALSE(o.has_loop || o.has_ctl || o.has_tach || o.clear);
  TEST_ASSERT_EQUAL_UINT32(kActuatorBenchDefaultMs, o.last_ms);

  TEST_ASSERT_TRUE(actuatorBenchParse("  fan=on loop=open  ctl=140 tach=no for=120 ", &o));
  TEST_ASSERT_TRUE(o.has_fan && o.fan_on && o.has_loop && o.has_ctl && o.has_tach);
  TEST_ASSERT_EQUAL(BenchChoice::No, o.loop);
  TEST_ASSERT_EQUAL(BenchChoice::No, o.tach);
  TEST_ASSERT_EQUAL_UINT32(140, o.ctl_pwm);
  TEST_ASSERT_EQUAL_UINT32(120000, o.last_ms);

  TEST_ASSERT_TRUE(actuatorBenchParse("fan=auto loop=closed tach=yes ctl=stored", &o));
  TEST_ASSERT_TRUE(o.has_fan && !o.fan_on);
  TEST_ASSERT_EQUAL(BenchChoice::Yes, o.loop);
  TEST_ASSERT_EQUAL(BenchChoice::Yes, o.tach);
  TEST_ASSERT_TRUE(o.has_ctl);
  TEST_ASSERT_EQUAL_UINT32(0, o.ctl_pwm);

  TEST_ASSERT_TRUE(actuatorBenchParse("clear", &o));
  TEST_ASSERT_TRUE(o.clear);
}

void test_bench_parse_refuses_a_text_with_a_mistake(void)
{
  ActuatorBenchOrder o = {};
  o.ctl_pwm            = 77; // must be left alone
  const char *const bad[] = {
      "",          "   ",       "fan",        "fan=",        "fan=off",     "fan=ON",
      "fan=on x",  "loop=shut", "ctl=0",      "ctl=256",     "ctl=-1",      "ctl=12a",
      "ctl=",      "for=0",     "for=3601",   "for=1e3",     "tach=maybe",  "heater=on",
      "fan=on ctl=999", "fan=on;loop=open", "ctl=0000130000", "averyveryverylongwordthatdoesnotfit=1",
  };
  for (const char *text : bad) {
    TEST_ASSERT_FALSE_MESSAGE(actuatorBenchParse(text, &o), text);
    TEST_ASSERT_EQUAL_UINT32(77, o.ctl_pwm);
  }
  TEST_ASSERT_FALSE(actuatorBenchParse(nullptr, &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("fan=on", nullptr));
}

void test_bench_orders_end_by_themselves(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o = {};
  TEST_ASSERT_FALSE(bench.update(1000));
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on loop=open ctl=140 for=60", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(bench.update(1000));
  TEST_ASSERT_TRUE(bench.fanOn());
  FanSetup s = bench.setup(storedSetup());
  TEST_ASSERT_FALSE(s.pid_enabled);
  TEST_ASSERT_TRUE(s.has_feedback);
  TEST_ASSERT_EQUAL_UINT32(140, s.ctl_pwm);
  TEST_ASSERT_EQUAL_UINT32(255, s.supply_pwm);
  TEST_ASSERT_EQUAL_UINT32(30000, bench.leftMs(31000));

  TEST_ASSERT_TRUE(bench.update(60999));
  TEST_ASSERT_FALSE(bench.update(61000)); // time over: all back to the unit
  TEST_ASSERT_FALSE(bench.fanOn());
  s = bench.setup(storedSetup());
  TEST_ASSERT_TRUE(s.pid_enabled);
  TEST_ASSERT_EQUAL_UINT32(130, s.ctl_pwm);
  TEST_ASSERT_EQUAL_UINT32(0, bench.leftMs(61000));
}

void test_bench_new_text_restarts_the_time_and_keeps_the_rest(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o = {};
  actuatorBenchParse("fan=on tach=no for=60", &o);
  bench.apply(o, 0);
  actuatorBenchParse("ctl=150 for=100", &o);
  bench.apply(o, 50000);
  TEST_ASSERT_TRUE(bench.update(149999));
  TEST_ASSERT_TRUE(bench.fanOn());
  const FanSetup s = bench.setup(storedSetup());
  TEST_ASSERT_FALSE(s.has_feedback);
  TEST_ASSERT_EQUAL_UINT32(150, s.ctl_pwm);
  TEST_ASSERT_FALSE(bench.update(150000));
}

void test_bench_clear_and_auto(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o = {};
  actuatorBenchParse("fan=on loop=open", &o);
  bench.apply(o, 0);
  actuatorBenchParse("fan=auto", &o);
  bench.apply(o, 100);
  TEST_ASSERT_FALSE(bench.fanOn());
  TEST_ASSERT_TRUE(bench.update(200)); // the loop order is still in force
  actuatorBenchParse("clear", &o);
  bench.apply(o, 300);
  TEST_ASSERT_FALSE(bench.update(300));
  TEST_ASSERT_TRUE(bench.setup(storedSetup()).pid_enabled);
  // clear and a new order in the same text: only the new order stays.
  actuatorBenchParse("fan=on loop=open", &o);
  bench.apply(o, 400);
  actuatorBenchParse("clear fan=on", &o);
  bench.apply(o, 500);
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_TRUE(bench.setup(storedSetup()).pid_enabled);
}

void test_bench_clock_wrap(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o = {};
  actuatorBenchParse("fan=on for=60", &o);
  bench.apply(o, 0xFFFFF000u);
  TEST_ASSERT_TRUE(bench.update(0x00000100u)); // 4352 ms later, past the wrap
  TEST_ASSERT_FALSE(bench.update(0xFFFFF000u + 60000u));
}

void test_bench_selftest_is_one_shot_and_keeps_the_orders_in_force(void)
{
  ActuatorBenchOrder order;
  TEST_ASSERT_TRUE(actuatorBenchParse("selftest", &order));
  TEST_ASSERT_TRUE(order.selftest);
  TEST_ASSERT_FALSE(order.has_fan || order.clear);

  ActuatorBench bench;
  bench.apply(order, 1000);
  TEST_ASSERT_FALSE(bench.update(1000)); // nothing in force
  TEST_ASSERT_FALSE(bench.fanOn());

  ActuatorBenchOrder on;
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=10", &on));
  TEST_ASSERT_FALSE(on.selftest);
  bench.apply(on, 2000);
  bench.apply(order, 9000); // the test asked for while the fan order runs
  TEST_ASSERT_TRUE(bench.update(11000));
  TEST_ASSERT_FALSE(bench.update(12000)); // 10 s from the fan order, not from the test
}

// --- The heater order of the bench -----------------------------------------

void test_bench_heat_parse(void)
{
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=60", &o));
  TEST_ASSERT_TRUE(o.has_heat);
  TEST_ASSERT_EQUAL_UINT32(60, o.heat_duty);
  TEST_ASSERT_FALSE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=255 for=30", &o));
  TEST_ASSERT_EQUAL_UINT32(255, o.heat_duty);
  TEST_ASSERT_TRUE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=off", &o));
  TEST_ASSERT_TRUE(o.has_heat);
  TEST_ASSERT_EQUAL_UINT32(0, o.heat_duty);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=0", &o));
  TEST_ASSERT_EQUAL_UINT32(0, o.heat_duty);
  TEST_ASSERT_TRUE(actuatorBenchParse("heattest", &o));
  TEST_ASSERT_TRUE(o.heattest);
  TEST_ASSERT_FALSE(o.has_heat);
  TEST_ASSERT_FALSE(o.stucktest);
  TEST_ASSERT_TRUE(actuatorBenchParse("stucktest", &o));
  TEST_ASSERT_TRUE(o.stucktest);
  TEST_ASSERT_FALSE(o.heattest);
  TEST_ASSERT_FALSE(actuatorBenchParse("stucktest=1", &o));
  TEST_ASSERT_FALSE(o.lockclear);
  TEST_ASSERT_TRUE(actuatorBenchParse("lockclear", &o));
  TEST_ASSERT_TRUE(o.lockclear);
  TEST_ASSERT_FALSE(o.stucktest);
  TEST_ASSERT_FALSE(actuatorBenchParse("lockclear=1", &o));

  TEST_ASSERT_FALSE(actuatorBenchParse("heat=256", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("heat=on", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("heat=", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("heat=-5", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("heater=60", &o));
}

void test_bench_heat_lasts_ten_seconds_and_brings_the_fan(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=60", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(bench.update(1000));
  TEST_ASSERT_EQUAL_UINT32(60, bench.heatDuty());
  TEST_ASSERT_TRUE(bench.fanOn()); // never the heater without the fan
  TEST_ASSERT_EQUAL_UINT32(kHeaterBenchDefaultMs, bench.heatLeftMs(1000));
  TEST_ASSERT_TRUE(bench.update(1000 + kHeaterBenchDefaultMs - 1));
  TEST_ASSERT_EQUAL_UINT32(60, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.update(1000 + kHeaterBenchDefaultMs));
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.fanOn());
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatLeftMs(1000 + kHeaterBenchDefaultMs));
}

void test_bench_heat_time_is_capped(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40 for=30", &o));
  bench.apply(o, 0);
  TEST_ASSERT_EQUAL_UINT32(30000, bench.heatLeftMs(0));
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40 for=3600", &o));
  bench.apply(o, 0);
  TEST_ASSERT_EQUAL_UINT32(kHeaterBenchMaxMs, bench.heatLeftMs(0));
  TEST_ASSERT_TRUE(bench.update(kHeaterBenchMaxMs - 1));
  TEST_ASSERT_FALSE(bench.update(kHeaterBenchMaxMs));
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
}

void test_bench_heat_is_not_renewed_by_other_orders(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40", &o));
  bench.apply(o, 0);
  // A new text for the fan, with a long time, 5 s later.
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on ctl=140 for=600", &o));
  bench.apply(o, 5000);
  TEST_ASSERT_EQUAL_UINT32(40, bench.heatDuty());
  TEST_ASSERT_EQUAL_UINT32(5000, bench.heatLeftMs(5000));
  TEST_ASSERT_TRUE(bench.update(kHeaterBenchDefaultMs));
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty()); // the heater ended on its own time
  TEST_ASSERT_TRUE(bench.fanOn());                // the fan order goes on
  TEST_ASSERT_EQUAL_UINT32(140, bench.setup(storedSetup()).ctl_pwm);
}

void test_bench_heat_alone_does_not_renew_the_other_orders(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=20", &o));
  bench.apply(o, 0);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40 for=100", &o));
  bench.apply(o, 15000);
  TEST_ASSERT_EQUAL_UINT32(5000, bench.leftMs(15000));
  TEST_ASSERT_EQUAL_UINT32(100000, bench.heatLeftMs(15000));
  // The fan order ends; the heater order still holds the fan on.
  TEST_ASSERT_TRUE(bench.update(20000));
  TEST_ASSERT_EQUAL_UINT32(0, bench.leftMs(20000));
  TEST_ASSERT_EQUAL_UINT32(40, bench.heatDuty());
  TEST_ASSERT_TRUE(bench.fanOn());
}

void test_bench_heat_off_and_clear(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40", &o));
  bench.apply(o, 0);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=off", &o));
  bench.apply(o, 100);
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.update(100));

  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40", &o));
  bench.apply(o, 200);
  TEST_ASSERT_TRUE(actuatorBenchParse("clear", &o));
  bench.apply(o, 300);
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.fanOn());
  TEST_ASSERT_FALSE(bench.update(300));
}

void test_bench_heat_stopped_leaves_the_fan_order_in_force(void)
{
  // Current above the limit: the heater order ends, the fan goes on cooling.
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=60", &o));
  bench.apply(o, 0);
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=255 for=45", &o));
  bench.apply(o, 1000);
  bench.stopHeat();
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatLeftMs(2000));
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_TRUE(bench.update(2000));
}

void test_bench_heattest_is_one_shot_and_keeps_the_orders_in_force(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=20", &o));
  bench.apply(o, 0);
  TEST_ASSERT_TRUE(actuatorBenchParse("heattest", &o));
  bench.apply(o, 15000);
  TEST_ASSERT_EQUAL_UINT32(5000, bench.leftMs(15000));
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
}

void test_bench_stucktest_is_one_shot_and_keeps_the_orders_in_force(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=20", &o));
  bench.apply(o, 0);
  TEST_ASSERT_TRUE(actuatorBenchParse("stucktest", &o));
  bench.apply(o, 15000);
  TEST_ASSERT_EQUAL_UINT32(5000, bench.leftMs(15000));
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_TRUE(actuatorBenchParse("lockclear", &o));
  bench.apply(o, 16000);
  TEST_ASSERT_EQUAL_UINT32(4000, bench.leftMs(16000));
  TEST_ASSERT_TRUE(bench.fanOn());
}

void test_bench_heat_clock_wrap(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("heat=40", &o));
  const uint32_t start = 0xFFFFFFFFu - 3000u;
  bench.apply(o, start);
  TEST_ASSERT_TRUE(bench.update(start + 9999u));
  TEST_ASSERT_EQUAL_UINT32(40, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.update(start + 10000u));
}

void test_bench_hum_parse(void)
{
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on", &o));
  TEST_ASSERT_TRUE(o.has_hum);
  TEST_ASSERT_TRUE(o.hum_on);
  TEST_ASSERT_FALSE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=20", &o));
  TEST_ASSERT_TRUE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=off", &o));
  TEST_ASSERT_TRUE(o.has_hum);
  TEST_ASSERT_FALSE(o.hum_on);
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on", &o));
  TEST_ASSERT_FALSE(o.has_hum);

  TEST_ASSERT_FALSE(actuatorBenchParse("hum=1", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("hum=", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("hum", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("humidifier=on", &o));
}

void test_bench_hum_lasts_five_seconds_and_brings_the_fan(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(bench.update(1000));
  TEST_ASSERT_TRUE(bench.humOn());
  TEST_ASSERT_TRUE(bench.fanOn()); // never the mist without air
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_EQUAL_UINT32(kHumidifierBenchDefaultMs, bench.humLeftMs(1000));
  TEST_ASSERT_TRUE(bench.update(1000 + kHumidifierBenchDefaultMs - 1));
  TEST_ASSERT_TRUE(bench.humOn());
  TEST_ASSERT_FALSE(bench.update(1000 + kHumidifierBenchDefaultMs));
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_FALSE(bench.fanOn());
  TEST_ASSERT_EQUAL_UINT32(0, bench.humLeftMs(1000 + kHumidifierBenchDefaultMs));
}

void test_bench_hum_time_is_capped_and_only_hum_renews_it(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=3600", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_EQUAL_UINT32(kHumidifierBenchMaxMs, bench.humLeftMs(1000));

  // Another order does not renew it, and it does not renew the others.
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=600", &o));
  bench.apply(o, 31000);
  TEST_ASSERT_EQUAL_UINT32(kHumidifierBenchMaxMs - 30000u, bench.humLeftMs(31000));
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=10", &o));
  bench.apply(o, 41000);
  TEST_ASSERT_EQUAL_UINT32(10000, bench.humLeftMs(41000));
  TEST_ASSERT_EQUAL_UINT32(590000, bench.leftMs(41000));
  TEST_ASSERT_TRUE(bench.update(51000)); // the fan order is still there
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_TRUE(bench.fanOn());
}

void test_bench_hum_off_stop_and_clear(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=30", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=off", &o));
  bench.apply(o, 2000);
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_FALSE(bench.update(2000));

  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=30 fan=on", &o));
  bench.apply(o, 3000);
  bench.stopHum(); // overload of the connector
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_TRUE(bench.update(3010));

  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on for=30", &o));
  bench.apply(o, 4000);
  TEST_ASSERT_TRUE(actuatorBenchParse("clear", &o));
  bench.apply(o, 5000);
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_FALSE(bench.update(5000));
}

void test_bench_hum_clock_wrap(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("hum=on", &o));
  const uint32_t start = 0xFFFFFFFFu - 3000u;
  bench.apply(o, start);
  TEST_ASSERT_TRUE(bench.update(start + 4999u));
  TEST_ASSERT_TRUE(bench.humOn());
  TEST_ASSERT_FALSE(bench.update(start + 5000u));
}

void test_bench_lamp_parse(void)
{
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=25", &o));
  TEST_ASSERT_TRUE(o.has_lamp);
  TEST_ASSERT_EQUAL_UINT32(25, o.lamp_duty);
  TEST_ASSERT_FALSE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=255 for=20", &o));
  TEST_ASSERT_EQUAL_UINT32(255, o.lamp_duty);
  TEST_ASSERT_TRUE(o.has_for);
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=off", &o));
  TEST_ASSERT_TRUE(o.has_lamp);
  TEST_ASSERT_EQUAL_UINT32(0, o.lamp_duty);
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=0", &o));
  TEST_ASSERT_EQUAL_UINT32(0, o.lamp_duty);
  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on", &o));
  TEST_ASSERT_FALSE(o.has_lamp);

  TEST_ASSERT_FALSE(actuatorBenchParse("lamp=256", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("lamp=on", &o)); // a duty, on purpose
  TEST_ASSERT_FALSE(actuatorBenchParse("lamp=", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("lamp", &o));
  TEST_ASSERT_FALSE(actuatorBenchParse("lamp=-1", &o));
}

void test_bench_lamp_lasts_five_seconds_and_brings_the_fan(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=25", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(bench.update(1000));
  TEST_ASSERT_EQUAL_UINT32(25, bench.lampDuty());
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_EQUAL_UINT32(0, bench.heatDuty());
  TEST_ASSERT_FALSE(bench.humOn());
  TEST_ASSERT_EQUAL_UINT32(kLampBenchDefaultMs, bench.lampLeftMs(1000));
  TEST_ASSERT_TRUE(bench.update(1000 + kLampBenchDefaultMs - 1));
  TEST_ASSERT_EQUAL_UINT32(25, bench.lampDuty());
  TEST_ASSERT_FALSE(bench.update(1000 + kLampBenchDefaultMs));
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_FALSE(bench.fanOn());
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampLeftMs(1000 + kLampBenchDefaultMs));
}

void test_bench_lamp_time_is_capped_and_only_lamp_renews_it(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=40 for=3600", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_EQUAL_UINT32(kLampBenchMaxMs, bench.lampLeftMs(1000));

  TEST_ASSERT_TRUE(actuatorBenchParse("fan=on for=600", &o));
  bench.apply(o, 31000);
  TEST_ASSERT_EQUAL_UINT32(kLampBenchMaxMs - 30000u, bench.lampLeftMs(31000));
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=60 for=10", &o));
  bench.apply(o, 41000);
  TEST_ASSERT_EQUAL_UINT32(60, bench.lampDuty());
  TEST_ASSERT_EQUAL_UINT32(10000, bench.lampLeftMs(41000));
  TEST_ASSERT_EQUAL_UINT32(590000, bench.leftMs(41000));
  TEST_ASSERT_TRUE(bench.update(51000)); // the fan order is still there
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_TRUE(bench.fanOn());
}

void test_bench_lamp_off_stop_and_clear(void)
{
  ActuatorBench bench;
  ActuatorBenchOrder o;
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=25 for=30", &o));
  bench.apply(o, 1000);
  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=off", &o));
  bench.apply(o, 2000);
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_FALSE(bench.update(2000));

  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=25 for=30 fan=on", &o));
  bench.apply(o, 3000);
  bench.stopLamp(); // too much current
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_TRUE(bench.fanOn());
  TEST_ASSERT_TRUE(bench.update(3010));

  TEST_ASSERT_TRUE(actuatorBenchParse("lamp=25 for=30", &o));
  bench.apply(o, 4000);
  TEST_ASSERT_TRUE(actuatorBenchParse("clear", &o));
  bench.apply(o, 5000);
  TEST_ASSERT_EQUAL_UINT32(0, bench.lampDuty());
  TEST_ASSERT_FALSE(bench.update(5000));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_bench_selftest_is_one_shot_and_keeps_the_orders_in_force);
  RUN_TEST(test_off_writes_nothing);
  RUN_TEST(test_without_tachometer_fixed_duty_for_ever);
  RUN_TEST(test_loop_disabled_fixed_duty);
  RUN_TEST(test_open_loop_during_the_spin_up_then_the_loop_takes_over);
  RUN_TEST(test_duty_is_truncated_not_rounded);
  RUN_TEST(test_loop_settles_on_the_target);
  RUN_TEST(test_floor_of_the_duty_with_an_absurd_speed);
  RUN_TEST(test_blocked_fan_saturates_at_full_duty);
  RUN_TEST(test_order_off_stops_at_once_and_a_new_start_spins_up_again);
  RUN_TEST(test_alarm_cut_during_the_spin_up);
  RUN_TEST(test_alarm_cut_with_the_loop_closed_freezes_the_duty);
  RUN_TEST(test_loop_disabled_while_running_and_enabled_again);
  RUN_TEST(test_stored_duties_are_the_ones_written);
  RUN_TEST(test_bench_parse);
  RUN_TEST(test_bench_parse_refuses_a_text_with_a_mistake);
  RUN_TEST(test_bench_orders_end_by_themselves);
  RUN_TEST(test_bench_new_text_restarts_the_time_and_keeps_the_rest);
  RUN_TEST(test_bench_clear_and_auto);
  RUN_TEST(test_bench_clock_wrap);
  RUN_TEST(test_bench_heat_parse);
  RUN_TEST(test_bench_heat_lasts_ten_seconds_and_brings_the_fan);
  RUN_TEST(test_bench_heat_time_is_capped);
  RUN_TEST(test_bench_heat_is_not_renewed_by_other_orders);
  RUN_TEST(test_bench_heat_alone_does_not_renew_the_other_orders);
  RUN_TEST(test_bench_heat_off_and_clear);
  RUN_TEST(test_bench_heat_stopped_leaves_the_fan_order_in_force);
  RUN_TEST(test_bench_heattest_is_one_shot_and_keeps_the_orders_in_force);
  RUN_TEST(test_bench_stucktest_is_one_shot_and_keeps_the_orders_in_force);
  RUN_TEST(test_bench_heat_clock_wrap);
  RUN_TEST(test_bench_hum_parse);
  RUN_TEST(test_bench_hum_lasts_five_seconds_and_brings_the_fan);
  RUN_TEST(test_bench_hum_time_is_capped_and_only_hum_renews_it);
  RUN_TEST(test_bench_hum_off_stop_and_clear);
  RUN_TEST(test_bench_hum_clock_wrap);
  RUN_TEST(test_bench_lamp_parse);
  RUN_TEST(test_bench_lamp_lasts_five_seconds_and_brings_the_fan);
  RUN_TEST(test_bench_lamp_time_is_capped_and_only_lamp_renews_it);
  RUN_TEST(test_bench_lamp_off_stop_and_clear);
  return UNITY_END();
}
