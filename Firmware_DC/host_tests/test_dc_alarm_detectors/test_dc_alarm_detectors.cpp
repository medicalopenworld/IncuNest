// Alarm detectors of IncuNest-DC (alarm_detectors.h): same thresholds, times
// and gates as the checks of security.cpp of the current firmware.
#include <unity.h>

#include "alarm_detectors.h"
#include "alarm_inputs_fixture.h"
#include "modules/control/alarm_machine.h"
#include "protocol.h" // last: see alarm_detectors.cpp

namespace {

constexpr uint32_t kMin = 60u * 1000u;

AlarmDetectors det;

bool present(AlarmId id) { return alarm_machine_state(id) != ALARM_STATE_INACTIVE; }

} // namespace

void setUp(void)
{
  alarm_machine_init();
  det.reset();
}
void tearDown(void) {}

void test_all_well_declares_nothing(void)
{
  for (uint32_t t = 0; t <= 60000; t += 100) {
    det.update(alarmInputsAllWell(t), t);
    TEST_ASSERT_EQUAL_HEX32(0, alarm_machine_bitmask());
  }
}

void test_air_cutout_with_hysteresis(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c = 40.0f; // at the limit: not above it
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_THERMAL_CUTOUT));
  in.air_c = 40.1f;
  det.update(in, 2000);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.air_c = 39.1f; // below 40 - 0.5 but above 39 C: the heater stays cut
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  TEST_ASSERT_FALSE(alarm_machine_is_latched(ALARM_AIR_THERMAL_CUTOUT));
  in.air_c = 38.9f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
  // The heater is back, the alarm is not gone: it waits for a manual reset
  // (201.15.4.2.1 aa), DIF-159).
  TEST_ASSERT_TRUE(present(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(alarm_machine_is_latched(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(alarm_machine_reset(ALARM_AIR_THERMAL_CUTOUT, 3000));
  TEST_ASSERT_FALSE(present(ALARM_AIR_THERMAL_CUTOUT));
}

// A lower cut-out keeps its own 0.5 degC band: 38 C goes back at 37.5 C.
void test_air_cutout_rearm_below_39_keeps_the_band(void)
{
  AlarmInputs in   = alarmInputsAllWell(2000);
  in.air_cutout_c  = 38.0f;
  in.air_c         = 38.1f;
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.air_c = 37.6f;
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.air_c = 37.4f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
}

// The second air sensor trips the cut-out on its own: a primary sensor stuck
// low must not hide the overheating (DIF-160).
void test_air_cutout_on_the_redundant_sensor(void)
{
  AlarmInputs in     = alarmInputsAllWell(2000);
  in.air_c           = 35.0f; // stuck
  in.air_redundant_c = 40.2f;
  det.update(in, 2000);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.air_redundant_c = 39.2f;
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.air_redundant_c = 38.8f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
  // With no fresh reading the field reads 0 and the primary decides alone.
  in.air_redundant_c = 0.0f;
  in.air_c           = 40.2f;
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

void test_skin_cutout_with_hysteresis(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.skin_c = 37.6f;
  det.update(in, 2000);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_SKIN_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.skin_c = 37.35f; // inside the 0.2 degC band
  det.update(in, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  in.skin_c = 37.2f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
  TEST_ASSERT_TRUE(alarm_machine_is_latched(ALARM_SKIN_THERMAL_CUTOUT));
}

// ---- (S) finding PRB-87: a reading that fails is not a cold reading -------------

namespace {
// The sensors as their task keeps them: the last good reading and when it was.
struct FakeSensor {
  float last_c   = 0.0f;
  uint32_t ok_ms = 0;
  void good(float c, uint32_t t)
  {
    last_c = c;
    ok_ms  = t;
  }
};

// The detectors looked at every 100 ms from `from` to `to`, both included,
// with the sensors as they are: `air` and `skin` only change when the caller
// gives them a good reading.
void heldRun(AlarmInputs &in, const FakeSensor &air, const FakeSensor &skin, uint32_t from, uint32_t to)
{
  for (uint32_t t = from; t <= to; t += 100) {
    in.air_c            = alarmHeldTemperature(air.last_c, air.ok_ms);
    in.air_ok_ms        = air.ok_ms;
    in.skin_c           = alarmHeldTemperature(skin.last_c, skin.ok_ms);
    in.skin_ok_ms       = skin.ok_ms;
    in.hmi_last_line_ms = t;
    det.update(in, t);
  }
}
} // namespace

void test_a_sensor_that_never_read_gives_nothing_to_judge(void)
{
  TEST_ASSERT_EQUAL_FLOAT(0.0f, alarmHeldTemperature(41.0f, 0));
  TEST_ASSERT_EQUAL_FLOAT(41.0f, alarmHeldTemperature(41.0f, 1));
  // The humidity is held while fresh and reads 0 after that.
  TEST_ASSERT_EQUAL_FLOAT(0.0f, alarmHeldHumidity(55.0f, 0, 9000));
  TEST_ASSERT_EQUAL_FLOAT(55.0f, alarmHeldHumidity(55.0f, 9000, 9000));
  TEST_ASSERT_EQUAL_FLOAT(55.0f, alarmHeldHumidity(55.0f, 9000, 9000 + kAirSensorStaleMs));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, alarmHeldHumidity(55.0f, 9000, 9001 + kAirSensorStaleMs));
}

void test_a_skin_reading_that_fails_does_not_withdraw_the_cutout(void)
{
  AlarmInputs in           = alarmInputsAllWell(2000);
  in.temperature_control   = true; // air mode, at the temperature the air has
  in.desired_temperature_c = 30.0f;
  FakeSensor air, skin;
  air.good(30.0f, 2000);
  skin.good(37.9f, 2000); // above the 37.5 of these inputs
  heldRun(in, air, skin, 2000, 2000);
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());

  // The probe stops reading: one reading, a few, for ever. The cut stays, and
  // after 5 s the alarm of the probe comes on top of it.
  for (uint32_t t = 2100; t <= 60000; t += 100) {
    air.good(30.0f, t);
    heldRun(in, air, skin, t, t);
    TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
    TEST_ASSERT_TRUE(present(ALARM_SKIN_THERMAL_CUTOUT));
    TEST_ASSERT_FALSE(alarm_machine_is_latched(ALARM_SKIN_THERMAL_CUTOUT)); // still there
  }
  TEST_ASSERT_TRUE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));

  // Only a good reading under the limit withdraws it.
  skin.good(37.0f, 60100);
  air.good(30.0f, 60100);
  heldRun(in, air, skin, 60100, 60100);
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
  TEST_ASSERT_TRUE(alarm_machine_is_latched(ALARM_SKIN_THERMAL_CUTOUT));
}

void test_an_air_reading_that_fails_does_not_withdraw_the_cutout(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_redundant_c = 0.0f; // no second sensor to keep it up
  FakeSensor air, skin;
  air.good(40.3f, 2000);
  heldRun(in, air, skin, 2000, 2000);
  TEST_ASSERT_TRUE(present(ALARM_AIR_THERMAL_CUTOUT));
  heldRun(in, air, skin, 2100, 30000);
  TEST_ASSERT_TRUE(present(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_FALSE(alarm_machine_is_latched(ALARM_AIR_THERMAL_CUTOUT));
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

void test_a_reading_that_fails_does_not_withdraw_the_high_deviation(void)
{
  det.startStabilization(1000, 0);
  AlarmInputs in         = alarmInputsAllWell(2000);
  in.temperature_control = true;
  in.skin_mode           = true;
  in.desired_temperature_c = 36.0f;
  FakeSensor air, skin;
  air.good(30.0f, 2000);
  skin.good(37.2f, 2000); // 1.2 C over the set point, under the cut-out
  heldRun(in, air, skin, 2000, 2000);
  TEST_ASSERT_TRUE(present(ALARM_SKIN_TEMP_DEVIATION_HIGH));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  for (uint32_t t = 2100; t <= 4900; t += 100) {
    air.good(30.0f, t);
    heldRun(in, air, skin, t, t);
    // Before 2026-12-26 the probe read 0 here: the high deviation went, the
    // heater came back and the LOW deviation came instead.
    TEST_ASSERT_TRUE(present(ALARM_SKIN_TEMP_DEVIATION_HIGH));
    TEST_ASSERT_FALSE(present(ALARM_SKIN_TEMP_DEVIATION_LOW));
    TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  }
}

void test_cutout_does_not_wait_for_control(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.temperature_control = false;
  in.air_c = 41.0f;
  det.update(in, 2000);
  TEST_ASSERT_TRUE(present(ALARM_AIR_THERMAL_CUTOUT));
}

void test_air_sensor_that_never_reads(void)
{
  AlarmInputs in = alarmInputsAllWell(0);
  in.air_ok_ms = 0; // sensors started at 1000 ms
  det.update(in, 6000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, 6001);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_SENSOR_FAULT));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

void test_air_sensor_read_before_the_task_started(void)
{
  // A reading taken by the start-up, long before the periodic readings begin,
  // must not make the sensor look failed on the first check.
  AlarmInputs in = alarmInputsAllWell(0);
  in.air_ok_ms          = 500;
  in.sensors_started_ms = 9000;
  det.update(in, 9100);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, 14001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
}

void test_air_sensor_before_anything_started(void)
{
  AlarmInputs in = alarmInputsAllWell(0);
  in.air_ok_ms          = 0;
  in.sensors_started_ms = 0;
  det.update(in, 20000); // the count starts at the first look
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, 25001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
}

void test_air_sensor_lost_and_back(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  det.update(in, 15000); // exactly the limit
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  in.air_ok_ms = 16000;
  det.update(in, 16000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
}

void test_dead_sensor_stays_failed_when_the_clock_wraps(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  // 49.7 days later the 32-bit clock shows 12000 again: "2 s after the last
  // reading". Still failed; only a new reading clears it.
  det.update(in, 12000);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  in.air_ok_ms = 12500;
  det.update(in, 12500);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
}

// The start of the periodic readings is a fixed stamp. After 24.9 days of
// uptime it is more than half the range of the 32-bit clock behind every new
// reading, and must not pass for the later of the two.
void test_air_sensor_lost_after_25_days_of_uptime(void)
{
  const uint32_t day25 = 25u * 24u * 3600u * 1000u; // above 2^31 ms
  // The unit has been running all that time: the checks ran from the start.
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  in.air_ok_ms = day25;
  det.update(in, day25);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, day25 + 5000); // exactly the limit
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, day25 + 5001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
  in.air_ok_ms = day25 + 6000;
  det.update(in, day25 + 6000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
}

// The same, for checks that look for the first time that late.
void test_air_sensor_lost_after_25_days_first_look(void)
{
  const uint32_t day25 = 25u * 24u * 3600u * 1000u;
  AlarmInputs in = alarmInputsAllWell(day25);
  det.update(in, day25);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
  det.update(in, day25 + 5001);
  TEST_ASSERT_TRUE(present(ALARM_AIR_SENSOR_FAULT));
}

void test_skin_probe_lost_in_skin_mode_after_25_days_of_uptime(void)
{
  const uint32_t day25 = 25u * 24u * 3600u * 1000u;
  // 25 days with the control off, the probe reading all the time.
  AlarmInputs in = alarmInputsAllWell(10000);
  in.skin_ok_ms  = 10000;
  det.update(in, 10000);
  in.air_ok_ms           = day25;
  in.skin_ok_ms          = day25;
  in.temperature_control = true;
  in.skin_mode           = true;
  in.skin_c              = 36.0f;
  det.update(in, day25);
  TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  in.air_ok_ms = day25 + 5001;
  det.update(in, day25 + 5001); // the probe stopped reading at day25
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

// The sensors task may stamp a reading between the moment the alarm task read
// the clock and the moment it read the stamp: a stamp a few milliseconds
// after "now" is a fresh reading.
void test_reading_stamped_just_after_now_is_fresh(void)
{
  AlarmInputs in = alarmInputsAllWell(20000);
  det.update(in, 20000);
  in.air_ok_ms = 30003;
  det.update(in, 30000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_SENSOR_FAULT));
}

// The age the control and alarm tasks take of a stamp of another task.
void test_stamp_age_on_the_32_bit_clock(void)
{
  TEST_ASSERT_EQUAL_UINT32(0, alarmStampAgeMs(5000, 5000));
  TEST_ASSERT_EQUAL_UINT32(1200, alarmStampAgeMs(5000, 6200));
  // Across the wrap of the clock.
  TEST_ASSERT_EQUAL_UINT32(300, alarmStampAgeMs(UINT32_MAX - 99, 200));
  // More than half the range of the clock is still an age, not a negative one.
  TEST_ASSERT_EQUAL_UINT32(0x90000000u, alarmStampAgeMs(1000, 0x90000000u + 1000));
  // Stamped after "now" was taken: just now, also across the wrap.
  TEST_ASSERT_EQUAL_UINT32(0, alarmStampAgeMs(5003, 5000));
  TEST_ASSERT_EQUAL_UINT32(0, alarmStampAgeMs(2, UINT32_MAX - 1));
  TEST_ASSERT_EQUAL_UINT32(0, alarmStampAgeMs(5000 + kAlarmStampAheadMaxMs, 5000));
  // Further ahead than that it is an old stamp, about to be 49.7 days old.
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX - kAlarmStampAheadMaxMs,
                           alarmStampAgeMs(5000 + kAlarmStampAheadMaxMs + 1, 5000));
}

void test_skin_probe_missing_in_skin_mode(void)
{
  AlarmInputs in = alarmInputsAllWell(0);
  in.temperature_control = true;
  in.skin_mode           = true;
  in.desired_temperature_c = 0.0f; // keep the deviation checks out of this case
  in.air_ok_ms = 6001;
  det.update(in, 6001); // sensors started at 1000 ms, probe never read
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

void test_skin_probe_never_fitted_in_air_mode_is_not_a_fault(void)
{
  AlarmInputs in = alarmInputsAllWell(0);
  in.temperature_control = true;
  for (uint32_t t = 2000; t <= 120000; t += 1000) {
    in.air_ok_ms = t;
    in.air_c     = 36.0f;
    det.update(in, t);
    TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
    TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  }
}

void test_skin_probe_that_read_and_stopped_in_air_mode(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  in.temperature_control = true;
  in.air_c      = 36.0f;
  in.skin_ok_ms = 10000;
  det.update(in, 10000);
  in.air_ok_ms = 15001;
  det.update(in, 15001);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut()); // LOW priority, cuts nothing
}

void test_skin_fault_follows_the_mode_and_the_control(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  in.temperature_control   = true;
  in.skin_mode             = true;
  in.desired_temperature_c = 0.0f;
  in.skin_ok_ms            = 10000;
  det.update(in, 10000);
  in.air_ok_ms = 15001;
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  // To air mode: the condition of skin mode goes, that of air mode comes.
  in.skin_mode = false;
  in.desired_temperature_c = 25.0f;
  det.update(in, 15001);
  TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  TEST_ASSERT_TRUE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
  // Control off: the probe is not used, nothing to say.
  in.temperature_control = false;
  det.update(in, 15001);
  TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE));
  TEST_ASSERT_FALSE(present(ALARM_SKIN_SENSOR_FAULT_AIR_MODE));
}

void test_low_deviation_waits_for_the_window(void)
{
  const uint32_t start = 5 * kMin;
  det.startStabilization(start);
  AlarmInputs in = alarmInputsAllWell(start);
  in.temperature_control = true; // set point 36, air 25
  det.update(in, start);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
  in.air_ok_ms = in.hmi_last_line_ms = start + 30 * kMin - 1;
  det.update(in, start + 30 * kMin - 1);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
  in.air_ok_ms = in.hmi_last_line_ms = start + 30 * kMin;
  det.update(in, start + 30 * kMin);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_TEMP_DEVIATION_LOW));
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut()); // the cold side must keep heating
  TEST_ASSERT_FALSE(present(ALARM_SKIN_TEMP_DEVIATION_LOW));
}

void test_high_deviation_cuts_at_once_and_announces_after_the_window(void)
{
  const uint32_t start = 5 * kMin;
  det.startStabilization(start);
  AlarmInputs in = alarmInputsAllWell(start + kMin);
  in.temperature_control = true;
  in.air_c = 37.1f; // set point 36
  det.update(in, start + kMin);
  TEST_ASSERT_EQUAL(ALARM_STATE_PENDING, alarm_machine_state(ALARM_AIR_TEMP_DEVIATION_HIGH));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  TEST_ASSERT_FALSE(alarm_machine_audio_required());
  // Announced when what was left of the window (29 min) has gone by.
  in.air_ok_ms = in.hmi_last_line_ms = start + 30 * kMin;
  det.update(in, start + 30 * kMin);
  alarm_machine_tick(start + 30 * kMin);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_TEMP_DEVIATION_HIGH));
}

void test_high_deviation_hysteresis(void)
{
  det.startStabilization(1000, 0); // resumed therapy: no window
  AlarmInputs in = alarmInputsAllWell(2000);
  in.temperature_control = true;
  in.air_c = 37.0f; // exactly +1: not above
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
  in.air_c = 37.1f;
  det.update(in, 2000);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_TEMP_DEVIATION_HIGH));
  in.air_c = 36.97f; // inside the 0.05 degC band
  det.update(in, 2000);
  TEST_ASSERT_TRUE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
  in.air_c = 36.9f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
}

void test_deviation_follows_the_mode(void)
{
  det.startStabilization(1000, 0);
  AlarmInputs in = alarmInputsAllWell(2000);
  in.temperature_control = true;
  in.skin_mode  = true;
  in.skin_ok_ms = 2000;
  in.skin_c     = 37.2f; // set point 36; below the skin cut-out (37.5)
  in.air_c      = 39.0f; // the air does not count in skin mode
  det.update(in, 2000);
  TEST_ASSERT_TRUE(present(ALARM_SKIN_TEMP_DEVIATION_HIGH));
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
  in.skin_c = 34.5f;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_SKIN_TEMP_DEVIATION_HIGH));
  TEST_ASSERT_TRUE(present(ALARM_SKIN_TEMP_DEVIATION_LOW));
  // Back to air mode: the pair of skin mode is withdrawn.
  in.skin_mode = false;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_SKIN_TEMP_DEVIATION_LOW));
  TEST_ASSERT_TRUE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
  // Control off: no deviation at all.
  in.temperature_control = false;
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_HIGH));
}

void test_window_counts_from_start_up_if_never_started(void)
{
  // As the current firmware after a cold start: the window runs from time 0.
  AlarmInputs in = alarmInputsAllWell(30 * kMin - 1);
  in.temperature_control = true;
  det.update(in, 30 * kMin - 1);
  TEST_ASSERT_FALSE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
  in.air_ok_ms = in.hmi_last_line_ms = 30 * kMin;
  det.update(in, 30 * kMin);
  TEST_ASSERT_TRUE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
}

void test_humidity_deviation(void)
{
  det.startStabilization(1000);
  AlarmInputs in = alarmInputsAllWell(2000);
  in.humidity_control = true;
  in.humidity_pct     = 45.0f; // set point 60
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION)); // inside the window
  // The humidity control went on at 2000: its window runs from there.
  in.air_ok_ms = in.hmi_last_line_ms = 1000 + 30 * kMin;
  det.update(in, 1000 + 30 * kMin);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  const uint32_t t = 2000 + 30 * kMin;
  in.air_ok_ms = in.hmi_last_line_ms = t;
  det.update(in, t);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_HUMIDITY_DEVIATION));
  in.humidity_pct = 51.0f; // 9 %RH away: inside the 5 %RH band
  det.update(in, t);
  TEST_ASSERT_TRUE(present(ALARM_HUMIDITY_DEVIATION));
  in.humidity_pct = 56.0f;
  det.update(in, t);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  in.humidity_pct = 75.0f; // too wet counts as well
  det.update(in, t);
  TEST_ASSERT_TRUE(present(ALARM_HUMIDITY_DEVIATION));
  in.humidity_control = false;
  det.update(in, t);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
}

// Finding PRB-81: the humidity control switched on with the temperature
// control already running, its window long over.
void test_humidity_switched_on_later_has_its_own_window(void)
{
  det.startStabilization(1000);
  AlarmInputs in = alarmInputsAllWell(2000);
  in.temperature_control = true;
  in.air_c               = 36.0f; // on the set point of alarmInputsAllWell
  in.desired_temperature_c = 36.0f;
  det.update(in, 2000);
  const uint32_t hour = 60 * kMin;
  in.air_ok_ms = in.hmi_last_line_ms = hour;
  det.update(in, hour);
  TEST_ASSERT_EQUAL_UINT32(0, det.stabilizationRemainingMs(hour));

  // Humidity on, 15 %RH below its set point as it always is at first.
  in.humidity_control = true;
  in.humidity_pct     = 45.0f;
  det.update(in, hour);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  TEST_ASSERT_EQUAL_UINT32(30 * kMin, det.humidityStabilizationRemainingMs(hour));
  // The window of the temperature is not touched: a low temperature is told.
  TEST_ASSERT_EQUAL_UINT32(0, det.stabilizationRemainingMs(hour));
  in.air_c = 33.0f;
  det.update(in, hour);
  TEST_ASSERT_TRUE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
  in.air_c = 36.0f;
  det.update(in, hour);

  uint32_t t = hour + 30 * kMin - 1000;
  in.air_ok_ms = in.hmi_last_line_ms = t;
  det.update(in, t);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  t = hour + 30 * kMin;
  in.air_ok_ms = in.hmi_last_line_ms = t;
  det.update(in, t);
  TEST_ASSERT_TRUE(present(ALARM_HUMIDITY_DEVIATION));

  // Off and on again: a new wait, whole.
  in.humidity_control = false;
  det.update(in, t);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  in.humidity_control = true;
  det.update(in, t + 100);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDITY_DEVIATION));
  TEST_ASSERT_EQUAL_UINT32(30 * kMin, det.humidityStabilizationRemainingMs(t + 100));
}

// Finding PRB-117: 49.7 days after the therapy started the 32-bit clock is back
// where the window began. A window that is over does not open again.
void test_a_window_that_is_over_stays_over_when_the_clock_wraps(void)
{
  const uint32_t start = 5000;
  det.startStabilization(start);
  AlarmInputs in = alarmInputsAllWell(start);
  in.temperature_control   = true;
  in.desired_temperature_c = 36.0f;
  in.air_c                 = 36.0f;
  in.humidity_control      = true;
  in.humidity_pct          = 60.0f;
  det.update(in, start);
  uint32_t t = start + 30 * kMin;
  in.air_ok_ms = in.hmi_last_line_ms = t;
  det.update(in, t);
  TEST_ASSERT_EQUAL_UINT32(0, det.stabilizationRemainingMs(t));
  TEST_ASSERT_EQUAL_UINT32(0, det.humidityStabilizationRemainingMs(t));

  // The clock has gone all the way round: one minute after the same stamp.
  t = start + kMin;
  in.air_ok_ms = in.hmi_last_line_ms = t;
  in.air_c        = 33.0f;
  in.humidity_pct = 40.0f;
  det.update(in, t);
  TEST_ASSERT_EQUAL_UINT32(0, det.stabilizationRemainingMs(t));
  TEST_ASSERT_EQUAL_UINT32(0, det.humidityStabilizationRemainingMs(t));
  TEST_ASSERT_TRUE(present(ALARM_AIR_TEMP_DEVIATION_LOW));
  TEST_ASSERT_TRUE(present(ALARM_HUMIDITY_DEVIATION));
}

// Findings PRB-07 and PRB-66: two notices decided elsewhere and told here.
void test_charger_fault_and_humidifier_overload_are_told_while_they_last(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_CHARGER_FAULT));
  TEST_ASSERT_FALSE(present(ALARM_HUMIDIFIER_OVERLOAD));

  in.charger_fault = true;
  det.update(in, 2100);
  TEST_ASSERT_TRUE(present(ALARM_CHARGER_FAULT));
  TEST_ASSERT_FALSE(present(ALARM_HUMIDIFIER_OVERLOAD));
  in.charger_fault = false; // the charger answers again
  det.update(in, 2200);
  TEST_ASSERT_FALSE(present(ALARM_CHARGER_FAULT));

  in.humidity_control   = true;
  in.humidifier_tripped = true;
  det.update(in, 2300);
  TEST_ASSERT_TRUE(present(ALARM_HUMIDIFIER_OVERLOAD));
  TEST_ASSERT_FALSE(present(ALARM_CHARGER_FAULT));
  // The humidity control switched off lifts the trip, and the notice with it.
  in.humidity_control   = false;
  in.humidifier_tripped = false;
  det.update(in, 2400);
  TEST_ASSERT_FALSE(present(ALARM_HUMIDIFIER_OVERLOAD));
}

void test_undervoltage_every_two_seconds(void)
{
  AlarmInputs in = alarmInputsAllWell(1000);
  in.system_voltage = 7.5f;
  det.update(in, 1000); // not looked at yet: the first look is after 2 s
  TEST_ASSERT_FALSE(present(ALARM_SUPPLY_UNDERVOLTAGE));
  in.air_ok_ms = in.hmi_last_line_ms = 2001;
  det.update(in, 2001);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_SUPPLY_UNDERVOLTAGE));
  in.system_voltage = 12.0f;
  det.update(in, 3000); // recovered, but not looked at until 4001
  TEST_ASSERT_TRUE(present(ALARM_SUPPLY_UNDERVOLTAGE));
  in.air_ok_ms = in.hmi_last_line_ms = 4002;
  det.update(in, 4002);
  // Looked at and back, but it has to stay back for a while (PRB-47).
  TEST_ASSERT_TRUE(present(ALARM_SUPPLY_UNDERVOLTAGE));
}

namespace {
// The supply detector looked at every 10 ms from `from` to `to`, both
// included, with this voltage. Returns whether the undervoltage is there.
bool supplyRun(AlarmInputs &in, float volts, uint32_t from, uint32_t to)
{
  in.system_voltage = volts;
  for (uint32_t t = from; t <= to; t += 10) {
    in.air_ok_ms = in.hmi_last_line_ms = t;
    det.update(in, t);
  }
  return present(ALARM_SUPPLY_UNDERVOLTAGE);
}
} // namespace

void test_undervoltage_ends_after_a_minute_back(void)
{
  // Finding PRB-47: the alarm sheds every load and the supply comes back up at
  // once. It only counts as back after 60 s without a break.
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_TRUE(supplyRun(in, 7.5f, 1000, 5000));
  TEST_ASSERT_TRUE(supplyRun(in, 12.0f, 5010, 5010 + kSupplyRecoverHoldMs - 2 * kSupplyCheckPeriodMs));
  // Within one more minute it is over.
  TEST_ASSERT_FALSE(supplyRun(in, 12.0f, 70000, 70000 + kSupplyRecoverHoldMs));
}

void test_undervoltage_does_not_end_under_the_recovery_voltage(void)
{
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_TRUE(supplyRun(in, 7.5f, 1000, 5000));
  // Above the limit, under the recovery voltage: for ever.
  TEST_ASSERT_TRUE(supplyRun(in, 9.9f, 5010, 605000));
  // The recovery voltage itself is enough.
  TEST_ASSERT_FALSE(supplyRun(in, kSupplyRecoverV, 605010, 605010 + kSupplyRecoverHoldMs + 3 * kSupplyCheckPeriodMs));
}

void test_a_dip_while_coming_back_starts_the_wait_again(void)
{
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_TRUE(supplyRun(in, 7.5f, 1000, 5000));
  uint32_t t = 5010;
  for (int i = 0; i < 5; i++) {
    // 50 s back, then 4 s between the limit and the recovery voltage.
    TEST_ASSERT_TRUE(supplyRun(in, 12.0f, t, t + 50000));
    t += 50010;
    TEST_ASSERT_TRUE(supplyRun(in, 9.0f, t, t + 4000));
    t += 4010;
  }
  // And a reading lost while coming back does the same.
  TEST_ASSERT_TRUE(supplyRun(in, 12.0f, t, t + 50000));
  t += 50010;
  in.supply_monitor_present = false;
  TEST_ASSERT_TRUE(supplyRun(in, 12.0f, t, t + 4000));
  t += 4010;
  in.supply_monitor_present = true;
  TEST_ASSERT_TRUE(supplyRun(in, 12.0f, t, t + 50000));
  t += 50010;
  TEST_ASSERT_FALSE(supplyRun(in, 12.0f, t, t + 20000));
}

void test_undervoltage_stays_without_a_reading(void)
{
  // Found, and then the monitor gives nothing: no proof that it is back.
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_TRUE(supplyRun(in, 7.5f, 1000, 5000));
  TEST_ASSERT_TRUE(supplyRun(in, 0.0f, 5010, 305000));
  in.supply_monitor_present = false;
  TEST_ASSERT_TRUE(supplyRun(in, 12.0f, 305010, 605000));
}

void test_a_supply_that_was_never_low_needs_no_wait(void)
{
  // Between the limit and the recovery voltage from the start: no alarm.
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_FALSE(supplyRun(in, 9.0f, 1000, 200000));
}

void test_undervoltage_needs_a_reading(void)
{
  AlarmInputs in = alarmInputsAllWell(3000);
  in.system_voltage = 0.0f; // 0 V is "no reading", not undervoltage
  det.update(in, 3000);
  TEST_ASSERT_FALSE(present(ALARM_SUPPLY_UNDERVOLTAGE));
  in.system_voltage         = 5.0f;
  in.supply_monitor_present = false;
  in.air_ok_ms = in.hmi_last_line_ms = 6000;
  det.update(in, 6000);
  TEST_ASSERT_FALSE(present(ALARM_SUPPLY_UNDERVOLTAGE));
  in.system_voltage         = 8.0f; // the limit itself is not undervoltage
  in.supply_monitor_present = true;
  in.air_ok_ms = in.hmi_last_line_ms = 9000;
  det.update(in, 9000);
  TEST_ASSERT_FALSE(present(ALARM_SUPPLY_UNDERVOLTAGE));
}

void test_display_never_seen(void)
{
  AlarmInputs in = alarmInputsAllWell(15000);
  in.hmi_ever_seen    = false;
  in.hmi_last_line_ms = 0;
  det.update(in, 15000);
  TEST_ASSERT_FALSE(present(ALARM_HMI_LINK_LOST));
  in.air_ok_ms = 15001;
  det.update(in, 15001);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_HMI_LINK_LOST));
  // The display appears: the alarm goes by itself.
  in.hmi_ever_seen    = true;
  in.hmi_last_line_ms = 20000;
  in.air_ok_ms        = 20000;
  det.update(in, 20000);
  TEST_ASSERT_FALSE(present(ALARM_HMI_LINK_LOST));
}

void test_display_goes_silent(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  in.air_ok_ms = 15000;
  det.update(in, 15000);
  TEST_ASSERT_FALSE(present(ALARM_HMI_LINK_LOST));
  in.air_ok_ms = 15001;
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
}

// The link task stamps each line of the display with its own reading of the
// clock. A line that arrives between the moment the alarm task read the clock
// and the moment it read that stamp is 1 ms "in the future": the display has
// just spoken, it has not been silent for 49.7 days.
void test_display_line_stamped_just_after_now_is_not_a_lost_link(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  in.air_ok_ms        = 11000;
  in.hmi_last_line_ms = 11001;
  det.update(in, 11000);
  TEST_ASSERT_FALSE(present(ALARM_HMI_LINK_LOST));
}

// Finding PRB-134: after 49.7 days of silence the age of the last line is small
// again, and the alarm went away for some 15 s.
void test_lost_link_stays_lost_when_the_clock_wraps(void)
{
  AlarmInputs in = alarmInputsAllWell(10000);
  det.update(in, 10000);
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
  // One wrap later: 1 s "before" the last line, the same instant, 3 s after.
  const uint32_t later[] = {0x80000000u, UINT32_MAX - 5, 9000, 10000, 13000, 15000, 15001, 40000};
  for (uint32_t t : later) {
    det.update(in, t);
    TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
  }
  // A new line: the link is back.
  in.hmi_last_line_ms = 41000;
  det.update(in, 41000);
  TEST_ASSERT_FALSE(present(ALARM_HMI_LINK_LOST));
  // And it can be lost again.
  det.update(in, 46001);
  TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
}

void test_board_without_a_display_stays_alarmed_when_the_clock_wraps(void)
{
  AlarmInputs in      = alarmInputsAllWell(15001);
  in.hmi_ever_seen    = false;
  in.hmi_last_line_ms = 0;
  det.update(in, 15001);
  TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
  const uint32_t later[] = {UINT32_MAX, 0, 5000, 15000, 15001};
  for (uint32_t t : later) {
    det.update(in, t);
    TEST_ASSERT_TRUE(present(ALARM_HMI_LINK_LOST));
  }
}

// What the owner of a stamp hands out (finding PRB-134).
void test_stamp_kept_from_growing_too_old(void)
{
  TEST_ASSERT_EQUAL_UINT32(0, alarmStampKeptPast(0, 123456)); // never
  TEST_ASSERT_EQUAL_UINT32(5000, alarmStampKeptPast(5000, 5000));
  TEST_ASSERT_EQUAL_UINT32(5000, alarmStampKeptPast(5000, 5000 + kAlarmStampOldMs));
  TEST_ASSERT_EQUAL_UINT32(5003, alarmStampKeptPast(5003, 5000)); // stamped just after now
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX - 99, alarmStampKeptPast(UINT32_MAX - 99, 200));
  // Too old: moved forward, still far in the past.
  TEST_ASSERT_EQUAL_UINT32(5001 + kAlarmStampOldMs - kAlarmStampKeptMs,
                           alarmStampKeptPast(5000, 5001 + kAlarmStampOldMs));
  // Never 0, which means "never read".
  TEST_ASSERT_EQUAL_UINT32(1, alarmStampKeptPast(kAlarmStampKeptMs - kAlarmStampOldMs - 1,
                                                 kAlarmStampKeptMs));

  // A reading that stopped for good, handed out once a minute for 120 days:
  // it never looks fresh again, and it never reads as "never".
  uint32_t stamp = 20000;
  uint32_t now   = 20000;
  for (uint32_t minute = 1; minute <= 120u * 24u * 60u; ++minute) {
    now += 60000u; // wraps twice on the way
    stamp = alarmStampKeptPast(stamp, now);
    TEST_ASSERT_NOT_EQUAL(0, stamp);
    if (alarmStampAgeMs(stamp, now) < 60000u) {
      TEST_FAIL_MESSAGE("a dead reading looked fresh");
    }
  }
  // The same stamp left alone does look fresh one wrap later.
  TEST_ASSERT_EQUAL_UINT32(1000, alarmStampAgeMs(20000, 21000));
}

void test_conditions_of_later_steps_are_left_alone(void)
{
  // Whoever declares them (the bench today, their detector later) is not
  // overridden by a pass of these checks.
  const AlarmId later[] = {ALARM_HEATER_FAULT, ALARM_NOISE_HIGH, ALARM_SENSORBOARD_LINK_LOST,
                           ALARM_SENSORBOARD_DOOR_FAULT};
  for (AlarmId id : later) {
    alarm_machine_condition(id, true, 2000);
  }
  det.update(alarmInputsAllWell(3000), 3000);
  for (AlarmId id : later) {
    TEST_ASSERT_TRUE(present(id));
  }
}

// --- the current monitor of the heater (finding PRB-41) ---------------------------

namespace {
// The check looked at every 10 ms from `from` to `to`, both included. Returns
// whether the fault of the monitor is there.
bool monitorRun(AlarmInputs &in, uint32_t from, uint32_t to)
{
  for (uint32_t t = from; t <= to; t += 10) {
    in.air_ok_ms = in.hmi_last_line_ms = t;
    det.update(in, t);
  }
  return present(ALARM_HEATER_SENSOR_FAULT);
}
} // namespace

void test_heater_monitor_that_answers_has_no_fault(void)
{
  AlarmInputs in = alarmInputsAllWell(1000);
  TEST_ASSERT_FALSE(monitorRun(in, 1000, 5000));
  // A failed reading now and then, short of losing it, is no fault.
  in.heater_monitor_fails = 7;
  TEST_ASSERT_FALSE(monitorRun(in, 5010, 9000));
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
}

void test_heater_monitor_lost_is_a_fault_for_as_long_as_it_lasts(void)
{
  AlarmInputs in         = alarmInputsAllWell(1000);
  in.heater_monitor_lost = true;
  in.heater_monitor_fails = 10;
  TEST_ASSERT_TRUE(monitorRun(in, 1000, 1000));
  // An hour without an answer: still there.
  for (uint32_t t = 1010; t < 3600000; t += 200) {
    in.heater_monitor_fails++;
    in.air_ok_ms = in.hmi_last_line_ms = t;
    det.update(in, t);
  }
  TEST_ASSERT_TRUE(present(ALARM_HEATER_SENSOR_FAULT));
}

void test_heater_monitor_fault_ends_after_a_minute_answering(void)
{
  // In the current firmware it lasts until the unit is switched off.
  AlarmInputs in          = alarmInputsAllWell(1000);
  in.heater_monitor_lost  = true;
  in.heater_monitor_fails = 10;
  TEST_ASSERT_TRUE(monitorRun(in, 1000, 3000));
  in.heater_monitor_lost = false;
  TEST_ASSERT_TRUE(monitorRun(in, 3010, 3010 + kHeaterMonitorRecoverHoldMs - 20));
  TEST_ASSERT_FALSE(monitorRun(in, 3010 + kHeaterMonitorRecoverHoldMs - 10,
                               3010 + kHeaterMonitorRecoverHoldMs + 10));
  // And it can come again.
  in.heater_monitor_lost = true;
  in.heater_monitor_fails += 10;
  TEST_ASSERT_TRUE(monitorRun(in, 70000, 70000));
}

void test_one_failed_reading_starts_the_minute_again(void)
{
  AlarmInputs in          = alarmInputsAllWell(1000);
  in.heater_monitor_lost  = true;
  in.heater_monitor_fails = 10;
  TEST_ASSERT_TRUE(monitorRun(in, 1000, 3000));
  in.heater_monitor_lost = false;
  // It answers, with one failed reading every 50 s: never a whole minute.
  uint32_t t = 3010;
  for (int i = 0; i < 20; ++i) {
    TEST_ASSERT_TRUE(monitorRun(in, t, t + 50000));
    t += 50010;
    in.heater_monitor_fails++;
  }
  // The last failed reading was at `t`: a minute from there.
  TEST_ASSERT_TRUE(monitorRun(in, t, t + kHeaterMonitorRecoverHoldMs - 20));
  TEST_ASSERT_FALSE(monitorRun(in, t + kHeaterMonitorRecoverHoldMs - 10,
                               t + kHeaterMonitorRecoverHoldMs + 20));
}

void test_heater_monitor_lost_again_during_the_minute_stays(void)
{
  AlarmInputs in          = alarmInputsAllWell(1000);
  in.heater_monitor_lost  = true;
  in.heater_monitor_fails = 10;
  TEST_ASSERT_TRUE(monitorRun(in, 1000, 3000));
  in.heater_monitor_lost = false;
  TEST_ASSERT_TRUE(monitorRun(in, 3010, 40000));
  in.heater_monitor_lost = true;
  in.heater_monitor_fails += 10;
  TEST_ASSERT_TRUE(monitorRun(in, 40010, 200000));
  in.heater_monitor_lost = false;
  // The minute counts from the new return, not from the first one.
  TEST_ASSERT_TRUE(monitorRun(in, 200010, 200010 + kHeaterMonitorRecoverHoldMs - 20));
  TEST_ASSERT_FALSE(monitorRun(in, 200010 + kHeaterMonitorRecoverHoldMs - 10,
                               200010 + kHeaterMonitorRecoverHoldMs + 20));
}

void test_the_minute_of_the_heater_monitor_survives_the_wrap_of_the_clock(void)
{
  const uint32_t start    = 0xFFFFFFFFu - 30000u;
  AlarmInputs in          = alarmInputsAllWell(start);
  in.sensors_started_ms   = start - 5000u;
  in.heater_monitor_lost  = true;
  in.heater_monitor_fails = 10;
  det.update(in, start);
  in.heater_monitor_lost = false;
  bool there             = true;
  for (uint32_t ms = 10; ms <= kHeaterMonitorRecoverHoldMs + 20; ms += 10) {
    const uint32_t t = start + ms;
    in.air_ok_ms = in.hmi_last_line_ms = (t != 0) ? t : 1;
    det.update(in, t);
    there = present(ALARM_HEATER_SENSOR_FAULT);
    if (ms < kHeaterMonitorRecoverHoldMs) {
      TEST_ASSERT_TRUE(there);
    }
  }
  TEST_ASSERT_FALSE(there);
}

// --- mains and battery (block B5) -----------------------------------------------

namespace {

// One reading of the mains every 200 ms, as the sensors task hands them over;
// the alarms look every 5 ms in between.
struct MainsFeed {
  uint32_t t       = 2000;
  uint32_t samples = 0;

  void reading(bool valid, bool present_now)
  {
    samples++;
    for (int i = 0; i < 40; i++, t += 5) {
      AlarmInputs in   = alarmInputsAllWell(t);
      in.mains_samples = samples;
      in.mains_valid   = valid;
      in.mains_present = present_now;
      det.update(in, t);
    }
  }
  void readings(int n, bool valid, bool present_now)
  {
    for (int i = 0; i < n; i++) {
      reading(valid, present_now);
    }
  }
};

} // namespace

void test_mains_never_seen_never_alarms(void)
{
  // The bench and the units fed through the battery terminals: the charger
  // answers "no input" from the first reading to the last.
  MainsFeed feed;
  feed.readings(300, true, false);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  TEST_ASSERT_FALSE(det.mainsDetector().mains_seen);
}

void test_mains_lost_after_two_readings_and_back_after_ten(void)
{
  MainsFeed feed;
  feed.reading(true, true);
  TEST_ASSERT_FALSE(det.mainsDetector().mains_seen); // one reading does not arm it
  feed.reading(true, true);
  TEST_ASSERT_TRUE(det.mainsDetector().mains_seen);

  feed.reading(true, false);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  feed.reading(true, false);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_MAINS_INTERRUPTION));
  // It stops nothing: the incubator keeps working on its battery.
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());

  feed.readings(9, true, true);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  feed.reading(true, true);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
}

void test_mains_one_bad_reading_is_not_an_interruption(void)
{
  MainsFeed feed;
  feed.readings(5, true, true);
  feed.reading(true, false);
  feed.reading(true, true);
  feed.reading(true, false);
  feed.reading(true, true);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
}

void test_mains_a_blind_charger_changes_nothing(void)
{
  MainsFeed feed;
  feed.readings(5, true, true);
  // Blind with the mains present: no alarm, however long.
  feed.readings(200, false, false);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  // Blind with the alarm declared: it stays.
  feed.readings(2, true, false);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  feed.readings(200, false, false);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
}

void test_mains_one_sample_per_reading_not_per_cycle(void)
{
  // The same "no mains" reading looked at 40 times by the alarms is one
  // sample: the second one is what declares.
  MainsFeed feed;
  feed.readings(2, true, true);
  feed.reading(true, false);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
  TEST_ASSERT_EQUAL_UINT8(1, det.mainsDetector().absent_streak);
}

void test_mains_alarm_held_by_the_bench_is_not_withdrawn(void)
{
  alarm_machine_condition(ALARM_MAINS_INTERRUPTION, true, 2000);
  det.hold(1u << ALARM_MAINS_INTERRUPTION);
  MainsFeed feed;
  feed.readings(20, true, true);
  TEST_ASSERT_TRUE(present(ALARM_MAINS_INTERRUPTION));
  det.hold(0);
  feed.reading(true, true);
  TEST_ASSERT_FALSE(present(ALARM_MAINS_INTERRUPTION));
}

void test_low_battery_is_switched_off_with_the_gauge(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.battery_low = true;
  det.update(in, 2000);
  TEST_ASSERT_EQUAL(PROTO_BATT_ENABLED != 0, present(ALARM_BATTERY_LOW));
}

// --- phototherapy lamp (step B4) ------------------------------------------------

void test_lamp_fault_follows_the_control_of_the_lamp(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  det.update(in, 2000);
  TEST_ASSERT_FALSE(present(ALARM_PHOTO_LAMP_FAULT));

  in            = alarmInputsAllWell(2010);
  in.lamp_fault = true;
  det.update(in, 2010);
  TEST_ASSERT_TRUE(present(ALARM_PHOTO_LAMP_FAULT));

  // Withdrawn as soon as the control of the lamp says so: its debounce and
  // its hysteresis are in photo_fault, not here.
  det.update(alarmInputsAllWell(2020), 2020);
  TEST_ASSERT_FALSE(present(ALARM_PHOTO_LAMP_FAULT));
}

// --- fan (step B1) ------------------------------------------------------------

namespace {

// A unit with tachometer and the fan running in closed loop on its target.
AlarmInputs fanRunning(uint32_t now_ms, float rpm = 4000.0f, float duty = 140.0f)
{
  AlarmInputs in      = alarmInputsAllWell(now_ms);
  in.fan_has_feedback = true;
  in.fan_pid_enabled  = true;
  in.fan_commanded    = true;
  in.fan_energised    = true;
  in.fan_loop_closed  = true;
  in.fan_rpm          = rpm;
  in.fan_pid_output   = duty;
  return in;
}

// Runs the checks every 10 ms from *t for `ms` with what `make` gives.
template <typename Make> void runFan(uint32_t *t, uint32_t ms, Make make)
{
  for (uint32_t end = *t + ms; *t < end; *t += 10) {
    det.update(make(*t), *t);
  }
}

} // namespace

void test_fan_failure_needs_the_spin_up_and_five_seconds_in_a_row(void)
{
  uint32_t t = 1000;
  // Stopped fan from the start: nothing during the spin-up (6 s)...
  runFan(&t, kFanSpinupGraceMs, [](uint32_t now) { return fanRunning(now, 0.0f); });
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
  // ... nor during the next 5 s less one pass...
  runFan(&t, kFanFailureSustainMs, [](uint32_t now) { return fanRunning(now, 0.0f); });
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
  // ... and then HIGH priority, cutting the heater.
  det.update(fanRunning(t, 0.0f), t);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_FAN_FAILURE));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
}

void test_fan_dip_shorter_than_five_seconds_is_not_a_failure(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now); });
  // The heater comes in and the supply sags: 4.9 s at 2500 rpm, then back.
  runFan(&t, 4900, [](uint32_t now) { return fanRunning(now, 2500.0f); });
  runFan(&t, 1000, [](uint32_t now) { return fanRunning(now, 3050.0f); });
  runFan(&t, 4900, [](uint32_t now) { return fanRunning(now, 2500.0f); });
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
}

void test_fan_failure_is_withdrawn_above_the_hysteresis(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 2000.0f); });
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE));
  runFan(&t, 5000, [](uint32_t now) { return fanRunning(now, 3299.0f); });
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE)); // above 3000, not above 3300
  det.update(fanRunning(t, 3300.0f), t);
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
  TEST_ASSERT_FALSE(alarm_machine_heater_must_cut());
}

void test_fan_failure_is_withdrawn_when_the_fan_is_not_energised(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 0.0f); });
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE));
  // Ordered off (or cut by an alarm): a fan that is not fed cannot be judged,
  // and the condition must not stay behind.
  AlarmInputs off   = fanRunning(t, 0.0f);
  off.fan_commanded = false;
  off.fan_energised = false;
  off.fan_loop_closed = false;
  det.update(off, t);
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
  // On again: a whole new spin-up before it can be declared.
  t += 10;
  runFan(&t, kFanSpinupGraceMs + kFanFailureSustainMs,
         [](uint32_t now) { return fanRunning(now, 0.0f); });
  TEST_ASSERT_FALSE(present(ALARM_FAN_FAILURE));
  det.update(fanRunning(t, 0.0f), t);
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE));
}

void test_without_tachometer_the_fan_checks_say_nothing(void)
{
  // What the start-up test declared stays: there is nothing to measure with.
  alarm_machine_condition(ALARM_FAN_FAILURE, true, 500);
  uint32_t t = 1000;
  runFan(&t, 30000, [](uint32_t now) {
    AlarmInputs in      = fanRunning(now, 0.0f);
    in.fan_has_feedback = false;
    in.fan_loop_closed  = false;
    return in;
  });
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE));
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_needs_five_seconds_of_high_duty(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now); });
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
  runFan(&t, 3000, [](uint32_t now) { return fanRunning(now, 4000.0f, 220.0f); }); // at, not above
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
  runFan(&t, kAirBlockedSustainMs, [](uint32_t now) { return fanRunning(now, 4000.0f, 221.0f); });
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
  det.update(fanRunning(t, 4000.0f, 221.0f), t);
  TEST_ASSERT_EQUAL(ALARM_STATE_ACTIVE, alarm_machine_state(ALARM_AIR_OUTLET_BLOCKED));
  TEST_ASSERT_TRUE(alarm_machine_heater_must_cut());
  // Withdrawn at 200 or below, not between 200 and 220.
  t += 10;
  runFan(&t, 10000, [](uint32_t now) { return fanRunning(now, 4000.0f, 201.0f); });
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
  det.update(fanRunning(t, 4000.0f, 200.0f), t);
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_short_peak_of_duty_is_ignored(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now); });
  for (int i = 0; i < 5; ++i) {
    runFan(&t, 4900, [](uint32_t now) { return fanRunning(now, 4000.0f, 255.0f); });
    runFan(&t, 100, [](uint32_t now) { return fanRunning(now, 4000.0f, 215.0f); });
  }
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_is_not_judged_during_the_spin_up(void)
{
  // The loop closed (a restart of the control) with the duty at the top from
  // the first moment: the 6 s since the order do not count.
  uint32_t t = 1000;
  runFan(&t, kFanSpinupGraceMs + kAirBlockedSustainMs,
         [](uint32_t now) { return fanRunning(now, 4000.0f, 255.0f); });
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
  det.update(fanRunning(t, 4000.0f, 255.0f), t);
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_gives_way_to_a_fan_failure(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 4000.0f, 255.0f); });
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
  // The fan stops: the loop goes to the top, but that is the fan failure.
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 0.0f, 255.0f); });
  TEST_ASSERT_TRUE(present(ALARM_FAN_FAILURE));
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_is_withdrawn_when_the_fan_stops(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 4000.0f, 255.0f); });
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
  AlarmInputs off     = fanRunning(t);
  off.fan_commanded   = false;
  off.fan_energised   = false;
  off.fan_loop_closed = false;
  det.update(off, t);
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_declared_at_start_up_survives_until_measured(void)
{
  // The start-up test declared it and left the fan off with the loop open.
  alarm_machine_condition(ALARM_AIR_OUTLET_BLOCKED, true, 500);
  uint32_t t = 1000;
  runFan(&t, 30000, [](uint32_t now) {
    AlarmInputs in      = alarmInputsAllWell(now);
    in.fan_has_feedback = true;
    return in;
  });
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
  // The fan runs and the duty is normal: now it is measured, and withdrawn.
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now); });
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_with_the_loop_disabled_is_withdrawn(void)
{
  // With the loop disabled this check will never measure: a declaration of
  // the start-up test would stay for ever, and with it the heater cut.
  alarm_machine_condition(ALARM_AIR_OUTLET_BLOCKED, true, 500);
  AlarmInputs in      = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  in.fan_pid_enabled  = false;
  det.update(in, 1000);
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

void test_blocked_outlet_disabling_the_loop_withdraws_it(void)
{
  uint32_t t = 1000;
  runFan(&t, 20000, [](uint32_t now) { return fanRunning(now, 4000.0f, 255.0f); });
  TEST_ASSERT_TRUE(present(ALARM_AIR_OUTLET_BLOCKED));
  AlarmInputs open     = fanRunning(t, 4000.0f, 255.0f);
  open.fan_pid_enabled = false;
  open.fan_loop_closed = false;
  det.update(open, t);
  TEST_ASSERT_FALSE(present(ALARM_AIR_OUTLET_BLOCKED));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_fan_failure_needs_the_spin_up_and_five_seconds_in_a_row);
  RUN_TEST(test_fan_dip_shorter_than_five_seconds_is_not_a_failure);
  RUN_TEST(test_fan_failure_is_withdrawn_above_the_hysteresis);
  RUN_TEST(test_fan_failure_is_withdrawn_when_the_fan_is_not_energised);
  RUN_TEST(test_without_tachometer_the_fan_checks_say_nothing);
  RUN_TEST(test_blocked_outlet_needs_five_seconds_of_high_duty);
  RUN_TEST(test_blocked_outlet_short_peak_of_duty_is_ignored);
  RUN_TEST(test_blocked_outlet_is_not_judged_during_the_spin_up);
  RUN_TEST(test_blocked_outlet_gives_way_to_a_fan_failure);
  RUN_TEST(test_blocked_outlet_is_withdrawn_when_the_fan_stops);
  RUN_TEST(test_blocked_outlet_declared_at_start_up_survives_until_measured);
  RUN_TEST(test_blocked_outlet_with_the_loop_disabled_is_withdrawn);
  RUN_TEST(test_blocked_outlet_disabling_the_loop_withdraws_it);
  RUN_TEST(test_all_well_declares_nothing);
  RUN_TEST(test_air_cutout_with_hysteresis);
  RUN_TEST(test_air_cutout_rearm_below_39_keeps_the_band);
  RUN_TEST(test_air_cutout_on_the_redundant_sensor);
  RUN_TEST(test_a_sensor_that_never_read_gives_nothing_to_judge);
  RUN_TEST(test_a_skin_reading_that_fails_does_not_withdraw_the_cutout);
  RUN_TEST(test_an_air_reading_that_fails_does_not_withdraw_the_cutout);
  RUN_TEST(test_a_reading_that_fails_does_not_withdraw_the_high_deviation);
  RUN_TEST(test_skin_cutout_with_hysteresis);
  RUN_TEST(test_cutout_does_not_wait_for_control);
  RUN_TEST(test_air_sensor_that_never_reads);
  RUN_TEST(test_air_sensor_read_before_the_task_started);
  RUN_TEST(test_air_sensor_before_anything_started);
  RUN_TEST(test_air_sensor_lost_and_back);
  RUN_TEST(test_dead_sensor_stays_failed_when_the_clock_wraps);
  RUN_TEST(test_air_sensor_lost_after_25_days_of_uptime);
  RUN_TEST(test_air_sensor_lost_after_25_days_first_look);
  RUN_TEST(test_skin_probe_lost_in_skin_mode_after_25_days_of_uptime);
  RUN_TEST(test_reading_stamped_just_after_now_is_fresh);
  RUN_TEST(test_stamp_age_on_the_32_bit_clock);
  RUN_TEST(test_skin_probe_missing_in_skin_mode);
  RUN_TEST(test_skin_probe_never_fitted_in_air_mode_is_not_a_fault);
  RUN_TEST(test_skin_probe_that_read_and_stopped_in_air_mode);
  RUN_TEST(test_skin_fault_follows_the_mode_and_the_control);
  RUN_TEST(test_low_deviation_waits_for_the_window);
  RUN_TEST(test_high_deviation_cuts_at_once_and_announces_after_the_window);
  RUN_TEST(test_high_deviation_hysteresis);
  RUN_TEST(test_deviation_follows_the_mode);
  RUN_TEST(test_window_counts_from_start_up_if_never_started);
  RUN_TEST(test_humidity_deviation);
  RUN_TEST(test_humidity_switched_on_later_has_its_own_window);
  RUN_TEST(test_charger_fault_and_humidifier_overload_are_told_while_they_last);
  RUN_TEST(test_a_window_that_is_over_stays_over_when_the_clock_wraps);
  RUN_TEST(test_undervoltage_every_two_seconds);
  RUN_TEST(test_undervoltage_needs_a_reading);
  RUN_TEST(test_undervoltage_ends_after_a_minute_back);
  RUN_TEST(test_undervoltage_does_not_end_under_the_recovery_voltage);
  RUN_TEST(test_a_dip_while_coming_back_starts_the_wait_again);
  RUN_TEST(test_undervoltage_stays_without_a_reading);
  RUN_TEST(test_a_supply_that_was_never_low_needs_no_wait);
  RUN_TEST(test_display_never_seen);
  RUN_TEST(test_display_goes_silent);
  RUN_TEST(test_display_line_stamped_just_after_now_is_not_a_lost_link);
  RUN_TEST(test_lost_link_stays_lost_when_the_clock_wraps);
  RUN_TEST(test_board_without_a_display_stays_alarmed_when_the_clock_wraps);
  RUN_TEST(test_stamp_kept_from_growing_too_old);
  RUN_TEST(test_conditions_of_later_steps_are_left_alone);
  RUN_TEST(test_heater_monitor_that_answers_has_no_fault);
  RUN_TEST(test_heater_monitor_lost_is_a_fault_for_as_long_as_it_lasts);
  RUN_TEST(test_heater_monitor_fault_ends_after_a_minute_answering);
  RUN_TEST(test_one_failed_reading_starts_the_minute_again);
  RUN_TEST(test_heater_monitor_lost_again_during_the_minute_stays);
  RUN_TEST(test_the_minute_of_the_heater_monitor_survives_the_wrap_of_the_clock);
  RUN_TEST(test_lamp_fault_follows_the_control_of_the_lamp);
  RUN_TEST(test_mains_never_seen_never_alarms);
  RUN_TEST(test_mains_lost_after_two_readings_and_back_after_ten);
  RUN_TEST(test_mains_one_bad_reading_is_not_an_interruption);
  RUN_TEST(test_mains_a_blind_charger_changes_nothing);
  RUN_TEST(test_mains_one_sample_per_reading_not_per_cycle);
  RUN_TEST(test_mains_alarm_held_by_the_bench_is_not_withdrawn);
  RUN_TEST(test_low_battery_is_switched_off_with_the_gauge);
  return UNITY_END();
}
