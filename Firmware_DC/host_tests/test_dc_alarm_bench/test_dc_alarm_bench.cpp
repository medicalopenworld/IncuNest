// Bench aids of the alarm system (alarm_bench.h): made-up measurements and
// the text that asks for them.
#include <unity.h>

#include "alarm_bench.h"
#include "alarm_engine.h"
#include "alarm_inputs_fixture.h"
#include "modules/control/alarm_history.h"
#include "modules/control/alarm_machine.h"

namespace {

AlarmBenchCommand cmds[kAlarmBenchMaxCommands];
int count = 0;

bool parse(const char *text) { return alarmBenchParse(text, cmds, kAlarmBenchMaxCommands, &count); }

bool present(AlarmId id) { return alarm_machine_state(id) != ALARM_STATE_INACTIVE; }

} // namespace

void setUp(void)
{
  alarm_machine_init();
  alarm_history_init();
  count = -1;
}
void tearDown(void) {}

void test_parse_measurements(void)
{
  TEST_ASSERT_TRUE(parse("air=41.5 skin=38 hum=20 volt=7.5"));
  TEST_ASSERT_EQUAL_INT(4, count);
  TEST_ASSERT_TRUE(cmds[0].kind == AlarmBenchCommand::Kind::Sim);
  TEST_ASSERT_TRUE(cmds[0].channel == SimChannel::Air);
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Value);
  TEST_ASSERT_EQUAL_FLOAT(41.5f, cmds[0].value);
  TEST_ASSERT_EQUAL_UINT32(kSimDefaultMs, cmds[0].last_ms);
  TEST_ASSERT_TRUE(cmds[1].channel == SimChannel::Skin);
  TEST_ASSERT_TRUE(cmds[2].channel == SimChannel::Humidity);
  TEST_ASSERT_TRUE(cmds[3].channel == SimChannel::Voltage);
  TEST_ASSERT_EQUAL_FLOAT(7.5f, cmds[3].value);
}

void test_parse_fail_real_and_duration(void)
{
  TEST_ASSERT_TRUE(parse("  air=fail   for=120 skin=real "));
  TEST_ASSERT_EQUAL_INT(2, count);
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Fail);
  TEST_ASSERT_EQUAL_UINT32(120000, cmds[0].last_ms); // for= counts for the whole text
  TEST_ASSERT_TRUE(cmds[1].mode == SimMode::Real);
  TEST_ASSERT_TRUE(parse("air=-5"));
  TEST_ASSERT_EQUAL_FLOAT(-5.0f, cmds[0].value);
}

void test_parse_force_release_window_clear(void)
{
  TEST_ASSERT_TRUE(parse("force=12 release=5 release=all window=0 clear"));
  TEST_ASSERT_EQUAL_INT(5, count);
  TEST_ASSERT_TRUE(cmds[0].kind == AlarmBenchCommand::Kind::Force);
  TEST_ASSERT_EQUAL(ALARM_HEATER_FAULT, cmds[0].id);
  TEST_ASSERT_TRUE(cmds[1].kind == AlarmBenchCommand::Kind::Release);
  TEST_ASSERT_EQUAL(ALARM_FAN_FAILURE, cmds[1].id);
  TEST_ASSERT_TRUE(cmds[2].kind == AlarmBenchCommand::Kind::ReleaseAll);
  TEST_ASSERT_TRUE(cmds[3].kind == AlarmBenchCommand::Kind::Window);
  TEST_ASSERT_EQUAL_UINT16(0, cmds[3].minutes);
  TEST_ASSERT_TRUE(cmds[4].kind == AlarmBenchCommand::Kind::ClearSim);
  TEST_ASSERT_TRUE(parse("window=30"));
  TEST_ASSERT_EQUAL_UINT16(30, cmds[0].minutes);
}

void test_parse_rejects_what_it_does_not_understand(void)
{
  const char *bad[] = {
      "",          " ",          "air",        "air=",        "=3",         "air=41,5",
      "air=nan",   "air=inf",    "air=1e3",    "air=0x20",    "air=415",    "skin=-30",
      "hum=101",   "hum=fail",   "volt=fail",  "volt=31",     "force=0",    "force=28",
      "force=x",   "release=",   "window=31",  "window=-1",   "for=0",      "for=3601",
      "for=60",    "heater=3",   "air=40 bogus", "AIR=40",    "air=4 0",    "force=1234567",
      "air=40.0000000000000000000000001",
  };
  for (const char *text : bad) {
    if (parse(text)) {
      TEST_FAIL_MESSAGE(text);
    }
    TEST_ASSERT_EQUAL_INT(0, count);
  }
  // More commands than fit: nothing is taken.
  TEST_ASSERT_FALSE(parse("air=1 air=2 air=3 air=4 air=5 air=6 air=7 air=8 air=9"));
}

void test_value_replaces_the_measurement_and_ends_by_itself(void)
{
  AlarmSim sim;
  sim.set(SimChannel::Air, SimMode::Value, 41.0f, 1000, 60000);
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_ok_ms   = 0; // even a sensor that never read: the made-up one "reads"
  TEST_ASSERT_TRUE(sim.apply(&in, 2000));
  TEST_ASSERT_EQUAL_FLOAT(41.0f, in.air_c);
  TEST_ASSERT_EQUAL_UINT32(2000, in.air_ok_ms);
  TEST_ASSERT_EQUAL_FLOAT(50.0f, in.humidity_pct); // the rest untouched
  TEST_ASSERT_EQUAL_UINT32(59000, sim.leftMs(SimChannel::Air, 2000));

  in = alarmInputsAllWell(60999);
  TEST_ASSERT_TRUE(sim.apply(&in, 60999));
  in = alarmInputsAllWell(61000);
  TEST_ASSERT_FALSE(sim.apply(&in, 61000));
  TEST_ASSERT_EQUAL_FLOAT(25.0f, in.air_c);
  TEST_ASSERT_TRUE(sim.mode(SimChannel::Air) == SimMode::Real);
  TEST_ASSERT_EQUAL_UINT32(0, sim.leftMs(SimChannel::Air, 61000));
}

void test_the_time_is_capped(void)
{
  AlarmSim sim;
  sim.set(SimChannel::Voltage, SimMode::Value, 7.0f, 1000, 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_UINT32(kSimMaxMs, sim.leftMs(SimChannel::Voltage, 1000));
  sim.set(SimChannel::Voltage, SimMode::Value, 7.0f, 1000, 0);
  TEST_ASSERT_EQUAL_UINT32(kSimMaxMs, sim.leftMs(SimChannel::Voltage, 1000));
}

void test_made_up_cutout_through_the_engine(void)
{
  AlarmEngine engine;
  engine.init();
  AlarmSim sim;
  sim.set(SimChannel::Air, SimMode::Value, 41.0f, 1000, 10000);
  AlarmInputs in = alarmInputsAllWell(1000);
  sim.apply(&in, 1000);
  AlarmOutputs o = engine.cycle(in, 1000, 0, 127);
  TEST_ASSERT_TRUE(present(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  // When its time is over the real 25 degC is seen again: the heater comes
  // back and the alarm stays latched until a manual reset (DIF-159).
  in = alarmInputsAllWell(11000);
  sim.apply(&in, 11000);
  o = engine.cycle(in, 11000, 0, 127);
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_TRUE(alarm_machine_is_latched(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_EQUAL_INT(1, engine.resetLatched(ALARM_AIR_THERMAL_CUTOUT, 11010, nullptr));
  TEST_ASSERT_FALSE(present(ALARM_AIR_THERMAL_CUTOUT));
}

void test_made_up_air_failure(void)
{
  AlarmEngine engine;
  engine.init();
  AlarmSim sim;
  sim.set(SimChannel::Air, SimMode::Fail, 0.0f, 10000, 60000);
  for (uint32_t t = 10000; t <= 15000; t += 100) {
    AlarmInputs in = alarmInputsAllWell(t);
    TEST_ASSERT_TRUE(sim.apply(&in, t));
    TEST_ASSERT_EQUAL_FLOAT(25.0f, in.air_c); // the last good reading stays (PRB-87)
    TEST_ASSERT_EQUAL_FLOAT(0.0f, in.humidity_pct);
    engine.cycle(in, t, 0, 127);
    TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  }
  // Asked for again in the middle: the 5 s keep counting from the first time.
  sim.set(SimChannel::Air, SimMode::Fail, 0.0f, 15000, 60000);
  AlarmInputs in = alarmInputsAllWell(15001);
  sim.apply(&in, 15001);
  engine.cycle(in, 15001, 0, 127);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  // Back to real: a new good reading, the alarm goes.
  sim.set(SimChannel::Air, SimMode::Real, 0.0f, 16000, 0);
  in = alarmInputsAllWell(16000);
  TEST_ASSERT_FALSE(sim.apply(&in, 16000));
  engine.cycle(in, 16000, 0, 127);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
}

// Finding PRB-87 on the bench: `air=41.5`, then `air=fail`. The sensor that
// fails keeps the made-up 41.5, so the cut-out must stay.
void test_a_made_up_failure_keeps_the_made_up_value(void)
{
  AlarmEngine engine;
  engine.init();
  AlarmSim sim;
  sim.set(SimChannel::Air, SimMode::Value, 41.5f, 10000, 60000);
  AlarmInputs in = alarmInputsAllWell(10000);
  sim.apply(&in, 10000);
  engine.cycle(in, 10000, 0, 127);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());

  sim.set(SimChannel::Air, SimMode::Fail, 0.0f, 11000, 60000);
  for (uint32_t t = 11000; t <= 20000; t += 100) {
    in = alarmInputsAllWell(t);
    TEST_ASSERT_TRUE(sim.apply(&in, t));
    TEST_ASSERT_EQUAL_FLOAT(41.5f, in.air_c);
    // Asked for again in the middle: still the made-up value.
    if (t == 13000) {
      sim.set(SimChannel::Air, SimMode::Fail, 0.0f, t, 60000);
    }
    const AlarmOutputs out = engine.cycle(in, t, 0, 127);
    TEST_ASSERT_TRUE(out.heater_must_cut);
  }
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));

  // The same with the skin probe.
  sim.set(SimChannel::Skin, SimMode::Value, 38.6f, 20000, 60000);
  sim.set(SimChannel::Skin, SimMode::Fail, 0.0f, 20100, 60000);
  in = alarmInputsAllWell(20200);
  sim.apply(&in, 20200);
  TEST_ASSERT_EQUAL_FLOAT(38.6f, in.skin_c);
  // And a failure that follows the real reading leaves the real reading.
  sim.set(SimChannel::Skin, SimMode::Real, 0.0f, 20300, 0);
  sim.set(SimChannel::Skin, SimMode::Fail, 0.0f, 20400, 60000);
  in        = alarmInputsAllWell(20500);
  in.skin_c = 36.4f;
  sim.apply(&in, 20500);
  TEST_ASSERT_EQUAL_FLOAT(36.4f, in.skin_c);
}

void test_made_up_skin_probe_that_stops_in_air_mode(void)
{
  // On a bench with no probe fitted: `skin=fail` is a probe that read and
  // stopped, which is what air mode reports.
  AlarmEngine engine;
  engine.init();
  AlarmSim sim;
  sim.set(SimChannel::Skin, SimMode::Fail, 0.0f, 10000, 60000);
  AlarmInputs in = alarmInputsAllWell(15001);
  in.temperature_control   = true;
  in.desired_temperature_c = 25.0f;
  sim.apply(&in, 15001);
  engine.cycle(in, 15001, 0, 127);
  TEST_ASSERT_TRUE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
}

void test_made_up_mains(void)
{
  // The bench has no mains input at all: `mains=1` and `mains=0` are the only
  // way to walk the detector through an interruption there.
  TEST_ASSERT_TRUE(parse("mains=1 for=30"));
  TEST_ASSERT_EQUAL_INT(1, count);
  TEST_ASSERT_TRUE(cmds[0].channel == SimChannel::Mains);
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Value);
  TEST_ASSERT_TRUE(parse("mains=fail"));
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Fail);
  TEST_ASSERT_FALSE(parse("mains=2"));
  TEST_ASSERT_FALSE(parse("mains=on"));

  AlarmEngine engine;
  engine.init();
  AlarmSim sim;
  uint32_t t       = 10000;
  uint32_t samples = 0;
  const auto readings = [&](int n) {
    for (int i = 0; i < n; i++, t += 200) {
      AlarmInputs in   = alarmInputsAllWell(t);
      in.mains_samples = ++samples;
      in.mains_valid   = true; // the real charger: answering, no input
      in.mains_present = false;
      sim.apply(&in, t);
      engine.cycle(in, t, 0, 127);
    }
  };
  readings(20);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  sim.set(SimChannel::Mains, SimMode::Value, 1.0f, t, 600000);
  readings(5);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  sim.set(SimChannel::Mains, SimMode::Value, 0.0f, t, 600000);
  readings(1);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  readings(1);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  // No valid reading: the alarm stays.
  sim.set(SimChannel::Mains, SimMode::Fail, 0.0f, t, 600000);
  readings(20);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  sim.set(SimChannel::Mains, SimMode::Value, 1.0f, t, 600000);
  readings(9);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  readings(1);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
}

void test_made_up_voltage_and_clear(void)
{
  AlarmSim sim;
  sim.set(SimChannel::Voltage, SimMode::Value, 7.0f, 1000, 60000);
  sim.set(SimChannel::Humidity, SimMode::Value, 15.0f, 1000, 60000);
  AlarmInputs in = alarmInputsAllWell(2000);
  in.supply_monitor_present = false;
  TEST_ASSERT_TRUE(sim.apply(&in, 2000));
  TEST_ASSERT_EQUAL_FLOAT(7.0f, in.system_voltage);
  TEST_ASSERT_TRUE(in.supply_monitor_present);
  TEST_ASSERT_EQUAL_FLOAT(15.0f, in.humidity_pct);
  sim.clear();
  in = alarmInputsAllWell(2000);
  TEST_ASSERT_FALSE(sim.apply(&in, 2000));
  TEST_ASSERT_EQUAL_FLOAT(12.0f, in.system_voltage);
}

// The bench cannot unplug the current monitor of the heater: `hmon=fail` is
// the way to walk its check (finding PRB-41).
void test_made_up_heater_monitor(void)
{
  TEST_ASSERT_TRUE(parse("hmon=fail for=30"));
  TEST_ASSERT_EQUAL_INT(1, count);
  TEST_ASSERT_TRUE(cmds[0].channel == SimChannel::HeaterMonitor);
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Fail);
  TEST_ASSERT_TRUE(parse("hmon=1"));
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Value);
  TEST_ASSERT_TRUE(parse("hmon=real"));
  TEST_ASSERT_TRUE(cmds[0].mode == SimMode::Real);
  TEST_ASSERT_FALSE(parse("hmon=0"));
  TEST_ASSERT_FALSE(parse("hmon=2"));
  TEST_ASSERT_FALSE(parse("hmon=on"));

  AlarmSim sim;
  AlarmInputs in = alarmInputsAllWell(10000);
  sim.set(SimChannel::HeaterMonitor, SimMode::Fail, 0.0f, 10000, 30000);
  TEST_ASSERT_TRUE(sim.apply(&in, 10000));
  TEST_ASSERT_TRUE(in.heater_monitor_lost);
  // Read as answering, over a real loss.
  in                     = alarmInputsAllWell(20000);
  in.heater_monitor_lost = true;
  sim.set(SimChannel::HeaterMonitor, SimMode::Value, 1.0f, 20000, 30000);
  TEST_ASSERT_TRUE(sim.apply(&in, 20000));
  TEST_ASSERT_FALSE(in.heater_monitor_lost);
  // Its time over: the real one again.
  in                     = alarmInputsAllWell(60000);
  in.heater_monitor_lost = true;
  TEST_ASSERT_FALSE(sim.apply(&in, 60000));
  TEST_ASSERT_TRUE(in.heater_monitor_lost);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_measurements);
  RUN_TEST(test_parse_fail_real_and_duration);
  RUN_TEST(test_parse_force_release_window_clear);
  RUN_TEST(test_parse_rejects_what_it_does_not_understand);
  RUN_TEST(test_value_replaces_the_measurement_and_ends_by_itself);
  RUN_TEST(test_the_time_is_capped);
  RUN_TEST(test_made_up_cutout_through_the_engine);
  RUN_TEST(test_made_up_air_failure);
  RUN_TEST(test_a_made_up_failure_keeps_the_made_up_value);
  RUN_TEST(test_made_up_skin_probe_that_stops_in_air_mode);
  RUN_TEST(test_made_up_voltage_and_clear);
  RUN_TEST(test_made_up_mains);
  RUN_TEST(test_made_up_heater_monitor);
  return UNITY_END();
}
