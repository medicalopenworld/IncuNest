// The alarm engine of IncuNest-DC (alarm_engine.h): one cycle as
// securityCheck() of the current firmware, the requests of the operator and
// the forced conditions of the bench.
#include <unity.h>

#include "alarm_engine.h"
#include "alarm_inputs_fixture.h"
#include "alarm_policy.h"
#include "modules/control/alarm_history.h"
#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_test.h"

namespace {

constexpr uint32_t kPeak = 127;

AlarmEngine engine;

AlarmOutputs run(uint32_t now_ms, uint32_t epoch = 0)
{
  return engine.cycle(alarmInputsAllWell(now_ms), now_ms, epoch, kPeak);
}

uint32_t bit(AlarmId id) { return 1u << id; }

} // namespace

void setUp(void)
{
  engine.init();
  alarm_history_init();
}
void tearDown(void) {}

void test_quiet_when_all_is_well(void)
{
  for (uint32_t t = 0; t < 30000; t += 10) {
    const AlarmOutputs o = run(t);
    TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
    TEST_ASSERT_EQUAL_INT(0, o.event_count);
    TEST_ASSERT_EQUAL_UINT32(0, o.buzzer_duty);
    TEST_ASSERT_FALSE(o.heater_must_cut || o.fan_must_cut || o.blocks_control_start);
    TEST_ASSERT_FALSE(o.humidifier_must_cut);
    TEST_ASSERT_FALSE(o.lamp_must_cut);
    TEST_ASSERT_EQUAL_UINT8(ALARM_TEST_IDLE, o.test_priority);
  }
  TEST_ASSERT_EQUAL_size_t(0, alarm_history_count());
}

void test_raise_and_clear_make_events_and_history(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c = 40.5f;
  AlarmOutputs o = engine.cycle(in, 2000, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.bitmask);
  TEST_ASSERT_EQUAL_INT(1, o.count);
  TEST_ASSERT_EQUAL_INT(1, o.event_count);
  TEST_ASSERT_EQUAL(ALARM_AIR_THERMAL_CUTOUT, o.events[0].id);
  TEST_ASSERT_TRUE(o.events[0].active);
  TEST_ASSERT_TRUE(o.history_dirty);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_HIGH, o.audible_priority);
  TEST_ASSERT_TRUE(o.any_silenceable);

  const AlarmHistoryEntry *e = alarm_history_get(0);
  TEST_ASSERT_NOT_NULL(e);
  TEST_ASSERT_EQUAL_UINT8(ALARM_AIR_THERMAL_CUTOUT, e->id);
  TEST_ASSERT_EQUAL_UINT8(ALARM_PRIORITY_HIGH, e->priority);
  TEST_ASSERT_EQUAL_UINT8(0, e->resolved);
  TEST_ASSERT_EQUAL_UINT32(1700000000u, e->raisedEpoch);
  TEST_ASSERT_EQUAL_INT16(4000, e->limitCenti);
  TEST_ASSERT_EQUAL_INT16(4050, e->valueCenti);

  // No change, no event, nothing to store.
  in.air_ok_ms = in.hmi_last_line_ms = 2010;
  o = engine.cycle(in, 2010, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_INT(0, o.event_count);
  TEST_ASSERT_FALSE(o.history_dirty);

  in.air_c = 30.0f;
  in.air_ok_ms = in.hmi_last_line_ms = 4000;
  o = engine.cycle(in, 4000, 1700000002u, kPeak);
  // Cooled: the heater is back, the alarm waits for a manual reset (DIF-159).
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.bitmask);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.latched);
  TEST_ASSERT_EQUAL_INT(1, engine.resetLatched(ALARM_AIR_THERMAL_CUTOUT, 4500, nullptr));
  in.air_ok_ms = in.hmi_last_line_ms = 5000;
  o = engine.cycle(in, 5000, 1700000003u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_EQUAL_INT(1, o.event_count);
  TEST_ASSERT_FALSE(o.events[0].active);
  TEST_ASSERT_TRUE(o.history_dirty);
  TEST_ASSERT_FALSE(o.heater_must_cut);
  e = alarm_history_get(0);
  TEST_ASSERT_EQUAL_size_t(1, alarm_history_count()); // the same entry, now closed
  TEST_ASSERT_EQUAL_UINT8(1, e->resolved);
  TEST_ASSERT_EQUAL_UINT32(1700000003u, e->clearedEpoch);
}

// The temperature control off with a registered baby: declared once, it stays
// until the link task withdraws it (control on again, exit noted) or
// somebody resets it on the display. Either way it does not come back alone.
void test_control_off_with_a_baby_is_told_until_it_is_reset(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  AlarmOutputs o = engine.cycle(in, 2000, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);

  TEST_ASSERT_TRUE(engine.declare(ALARM_BABY_CONTROL_OFF, 2005));
  o = engine.cycle(in, 2010, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_BABY_CONTROL_OFF), o.bitmask);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_MEDIUM, o.audible_priority);
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.blocks_control_start);

  for (uint32_t t = 3000; t < 3600000; t += 60000) {
    in = alarmInputsAllWell(t);
    o  = engine.cycle(in, t, 1700000000u, kPeak);
    TEST_ASSERT_EQUAL_HEX32(bit(ALARM_BABY_CONTROL_OFF), o.bitmask);
  }
  int refused = 0;
  TEST_ASSERT_EQUAL_INT(1, engine.resetLatched(ALARM_BABY_CONTROL_OFF, 3600100, &refused));
  TEST_ASSERT_EQUAL_INT(0, refused);
  in = alarmInputsAllWell(3600200);
  o  = engine.cycle(in, 3600200, 1700003600u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  // A reset with nothing to reset (the operator was first) does nothing.
  TEST_ASSERT_EQUAL_INT(0, engine.resetLatched(ALARM_BABY_CONTROL_OFF, 3600300, &refused));
  TEST_ASSERT_EQUAL_INT(0, refused);
}

// Finding PRB-78: the notice of an interrupted therapy is declared once and
// stays, with its audio, until it is reset by hand. It cuts nothing.
void test_an_interrupted_therapy_is_told_until_it_is_reset(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  AlarmOutputs o = engine.cycle(in, 2000, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);

  TEST_ASSERT_TRUE(engine.declare(ALARM_THERAPY_INTERRUPTED, 2005));
  o = engine.cycle(in, 2010, 1700000000u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_THERAPY_INTERRUPTED), o.bitmask);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_MEDIUM, o.audible_priority);
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.blocks_control_start);

  // An hour later it is still there.
  for (uint32_t t = 3000; t < 3600000; t += 60000) {
    in = alarmInputsAllWell(t);
    o  = engine.cycle(in, t, 1700000000u, kPeak);
    TEST_ASSERT_EQUAL_HEX32(bit(ALARM_THERAPY_INTERRUPTED), o.bitmask);
  }
  // The manual reset of the display takes it away, and it does not come back.
  int refused = 0;
  TEST_ASSERT_EQUAL_INT(1, engine.resetLatched(ALARM_THERAPY_INTERRUPTED, 3600100, &refused));
  TEST_ASSERT_EQUAL_INT(0, refused);
  in = alarmInputsAllWell(3600200);
  o  = engine.cycle(in, 3600200, 1700003600u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  in = alarmInputsAllWell(3700000);
  o  = engine.cycle(in, 3700000, 1700003700u, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
}

// Finding PRB-136: a magnitude that does not fit in the hundredths of the
// history is kept at the edge instead of cast out of range.
void test_history_magnitude_out_of_range_is_kept_at_the_edge(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c       = 5000.0f; // 500 000 hundredths
  engine.cycle(in, 2000, 1700000000u, kPeak);
  const AlarmHistoryEntry *e = alarm_history_get(0);
  TEST_ASSERT_NOT_NULL(e);
  TEST_ASSERT_EQUAL_UINT8(ALARM_AIR_THERMAL_CUTOUT, e->id);
  TEST_ASSERT_EQUAL_INT16(INT16_MAX, e->valueCenti);
  TEST_ASSERT_EQUAL_INT16(4000, e->limitCenti);
}

void test_history_without_clock(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c = 41.0f;
  engine.cycle(in, 2000, 0, kPeak);
  in.air_c = 30.0f;
  engine.cycle(in, 2010, 0, kPeak);
  engine.resetLatched(ALARM_AIR_THERMAL_CUTOUT, 2015, nullptr);
  engine.cycle(in, 2020, 0, kPeak);
  const AlarmHistoryEntry *e = alarm_history_get(0);
  TEST_ASSERT_EQUAL_UINT8(1, e->resolved); // resolved although there is no time to stamp
  TEST_ASSERT_EQUAL_UINT32(0, e->clearedEpoch);
}

// A HIGH condition that does not latch (the thermal cut-outs do, DIF-159).
void test_brief_condition_still_sounds_its_minimum_burst(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  engine.force(ALARM_BATTERY_LOW, true);
  engine.cycle(in, 2000, 0, kPeak);
  engine.force(ALARM_BATTERY_LOW, false);
  in.air_ok_ms = in.hmi_last_line_ms = 2100;
  AlarmOutputs o = engine.cycle(in, 2100, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_TRUE(o.audio_required); // 6.10: at least half a HIGH burst
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_HIGH, o.audible_priority);
  in.air_ok_ms = in.hmi_last_line_ms = 2000 + ALARM_MIN_BURST_MS_HIGH;
  o = engine.cycle(in, 2000 + ALARM_MIN_BURST_MS_HIGH, 0, kPeak);
  TEST_ASSERT_FALSE(o.audio_required);
  TEST_ASSERT_EQUAL_UINT32(0, o.buzzer_duty);
}

void test_buzzer_follows_the_audio(void)
{
  engine.force(ALARM_FAN_FAILURE, true);
  int pulses = 0;
  bool on = false;
  for (uint32_t t = 1000; t < 11000; ++t) {
    const AlarmOutputs o = run(t);
    const bool now_on = o.buzzer_duty > 0;
    if (now_on && !on) {
      ++pulses;
    }
    on = now_on;
    TEST_ASSERT_TRUE(o.buzzer_duty <= kPeak);
  }
  TEST_ASSERT_EQUAL_INT(10, pulses); // one HIGH burst in its 10 s period
}

void test_silence_one_condition(void)
{
  engine.force(ALARM_FAN_FAILURE, true); // HIGH
  engine.force(ALARM_NOISE_HIGH, true);  // LOW
  AlarmOutputs o = run(1000);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_HIGH, o.audible_priority);

  TEST_ASSERT_EQUAL_INT(ALARM_STATE_SILENCED, engine.silence(ALARM_FAN_FAILURE, true, 1010));
  o = run(1020);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_FAN_FAILURE) | bit(ALARM_NOISE_HIGH), o.bitmask); // still shown
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_FAN_FAILURE), o.silenced);
  TEST_ASSERT_TRUE(o.audio_required);                         // the other one still sounds...
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_LOW, o.audible_priority);  // ... as what it is
  TEST_ASSERT_TRUE(o.heater_must_cut);                        // silencing cuts no protection
  TEST_ASSERT_EQUAL_UINT32(ALARM_AUDIO_PAUSE_MS - 10, o.silence_left_ms);

  // Resume (6.8.4).
  TEST_ASSERT_EQUAL_INT(ALARM_STATE_ACTIVE, engine.silence(ALARM_FAN_FAILURE, false, 2000));
  o = run(2010);
  TEST_ASSERT_EQUAL_HEX32(0, o.silenced);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_HIGH, o.audible_priority);
}

void test_the_pause_ends_by_itself(void)
{
  engine.force(ALARM_FAN_FAILURE, true);
  run(1000);
  engine.silence(ALARM_FAN_FAILURE, true, 1000);
  AlarmOutputs o = run(1000 + ALARM_AUDIO_PAUSE_MS - 1);
  TEST_ASSERT_FALSE(o.audio_required);
  TEST_ASSERT_FALSE(o.any_silenceable);
  o = run(1000 + ALARM_AUDIO_PAUSE_MS);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_TRUE(o.any_silenceable);
  TEST_ASSERT_EQUAL_HEX32(0, o.silenced);
}

void test_silence_all_and_a_new_alarm_still_sounds(void)
{
  engine.force(ALARM_FAN_FAILURE, true);
  engine.force(ALARM_PHOTO_LAMP_FAULT, true);
  run(1000);
  engine.silenceAll(1010);
  AlarmOutputs o = run(1020);
  TEST_ASSERT_FALSE(o.audio_required);
  TEST_ASSERT_EQUAL_HEX32(o.bitmask, o.silenced);
  // A condition that appears during the pause is not covered by it.
  engine.force(ALARM_NOISE_HIGH, true);
  o = run(1030);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_LOW, o.audible_priority);
}

// A forced condition that has a check of its own (the lamp, the air cut-out)
// is not withdrawn by that check in every cycle: it keeps its audio pause.
void test_forced_condition_with_detector_keeps_its_pause(void)
{
  engine.force(ALARM_AIR_THERMAL_CUTOUT, true);
  AlarmOutputs o = run(1000);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.bitmask);
  TEST_ASSERT_EQUAL_INT(1, o.event_count);
  engine.silence(ALARM_AIR_THERMAL_CUTOUT, true, 1010);
  for (uint32_t t = 1020; t < 1000 + ALARM_AUDIO_PAUSE_MS; t += 1000) {
    o = run(t);
    TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.silenced);
    TEST_ASSERT_EQUAL_INT(0, o.event_count); // and it is one alarm, not one per cycle
  }
  engine.force(ALARM_AIR_THERMAL_CUTOUT, false);
  o = run(1000 + ALARM_AUDIO_PAUSE_MS);
  // The check says there is no cut-out: the heater is back and the alarm
  // stays latched until a manual reset (DIF-159).
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.latched);
  engine.resetLatched(ALARM_AIR_THERMAL_CUTOUT, 1010 + ALARM_AUDIO_PAUSE_MS, nullptr);
  o = run(1020 + ALARM_AUDIO_PAUSE_MS);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
}

void test_forced_condition_without_detector(void)
{
  engine.force(ALARM_FAN_FAILURE, true);
  AlarmOutputs o = run(1000);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_FAN_FAILURE), o.bitmask);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
  TEST_ASSERT_FALSE(o.fan_must_cut); // a fan failure does not cut the fan
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_FAN_FAILURE), engine.forcedMask());
  o = run(1010);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_FAN_FAILURE), o.bitmask); // stays while forced
  engine.force(ALARM_FAN_FAILURE, false);
  o = run(1020);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_EQUAL_HEX32(0, engine.forcedMask());
}

void test_forced_condition_with_detector_goes_back_to_the_truth(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c = 41.0f; // really above the cut-out
  engine.force(ALARM_AIR_THERMAL_CUTOUT, true);
  engine.cycle(in, 2000, 0, kPeak);
  engine.force(ALARM_AIR_THERMAL_CUTOUT, false);
  AlarmOutputs o = engine.cycle(in, 2010, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.bitmask); // the detector still sees it
  TEST_ASSERT_EQUAL_INT(0, o.event_count);                           // and no false "cleared"
}

void test_releasing_what_was_not_forced_does_nothing(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c = 41.0f;
  engine.cycle(in, 2000, 0, kPeak);
  engine.force(ALARM_AIR_THERMAL_CUTOUT, false);
  engine.force(ALARM_NONE, true);
  engine.force(ALARM_COUNT, true);
  const AlarmOutputs o = engine.cycle(in, 2010, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.bitmask);
  TEST_ASSERT_EQUAL_HEX32(0, engine.forcedMask());
}

void test_heater_fault_latches_until_reset(void)
{
  engine.force(ALARM_HEATER_FAULT, true);
  AlarmOutputs o = run(1000);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
  TEST_ASSERT_TRUE(o.fan_must_cut); // no tachometer: the fan cannot be checked
  TEST_ASSERT_EQUAL_HEX32(0, o.latched); // present: nothing to reset yet
  int refused = -1;
  TEST_ASSERT_EQUAL_INT(0, engine.resetLatched(ALARM_NONE, 1005, &refused));
  TEST_ASSERT_EQUAL_INT(0, refused);

  engine.force(ALARM_HEATER_FAULT, false);
  o = run(1010);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_HEATER_FAULT), o.bitmask); // still signalled
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_HEATER_FAULT), o.latched);
  // On a unit without tachometer the fan stays cut while the fault is
  // signalled, and so does the heater with it (PRB-01): no heat without air.
  TEST_ASSERT_TRUE(o.fan_must_cut);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);   // the block follows the signal
  TEST_ASSERT_EQUAL_INT(0, o.event_count);

  TEST_ASSERT_EQUAL_INT(0, engine.resetLatched(ALARM_FAN_FAILURE, 1015, &refused)); // another id
  TEST_ASSERT_EQUAL_INT(1, engine.resetLatched(ALARM_HEATER_FAULT, 1020, &refused));
  o = run(1030);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_EQUAL_HEX32(0, o.latched);
  TEST_ASSERT_EQUAL_INT(1, o.event_count);
  TEST_ASSERT_FALSE(o.events[0].active);
}

void test_heater_fault_with_tachometer_leaves_the_fan(void)
{
  engine.force(ALARM_HEATER_FAULT, true);
  AlarmInputs in = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  AlarmOutputs o = engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.fan_must_cut);

  // The condition gone, the fault still latched: with the fan running the
  // heater cut follows the condition, as before PRB-01.
  engine.force(ALARM_HEATER_FAULT, false);
  in                  = alarmInputsAllWell(1010);
  in.fan_has_feedback = true;
  o                   = engine.cycle(in, 1010, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_HEATER_FAULT), o.latched);
  TEST_ASSERT_FALSE(o.fan_must_cut);
  TEST_ASSERT_FALSE(o.heater_must_cut);
}

void test_undervoltage_cuts_the_fan_and_blocks_the_start(void)
{
  // Undervoltage takes the fan down and, unlike the current firmware, the
  // heater with it (finding PRB-01; IEC 60601-2-19, 201.12.3.101).
  AlarmInputs in = alarmInputsAllWell(3000);
  in.system_voltage = 7.0f;
  const AlarmOutputs o = engine.cycle(in, 3000, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_SUPPLY_UNDERVOLTAGE), o.bitmask);
  TEST_ASSERT_TRUE(o.fan_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_MEDIUM, o.audible_priority);
}

void test_what_stops_the_humidifier(void)
{
  // A thermal cut-out.
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c       = 40.5f;
  AlarmOutputs o = engine.cycle(in, 2000, 0, kPeak);
  TEST_ASSERT_TRUE(o.humidifier_must_cut);
  engine.init();

  in        = alarmInputsAllWell(2000);
  in.skin_c = 38.0f;
  in.skin_ok_ms = 2000;
  o         = engine.cycle(in, 2000, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_SKIN_THERMAL_CUTOUT), o.bitmask);
  TEST_ASSERT_TRUE(o.humidifier_must_cut);
  engine.init();

  // The fan failure.
  run(1000);
  TEST_ASSERT_TRUE(engine.declare(ALARM_FAN_FAILURE, 1010));
  o = run(1010);
  TEST_ASSERT_TRUE(o.humidifier_must_cut);
  engine.init();

  // Whatever takes the fan down: undervoltage.
  in                = alarmInputsAllWell(3000);
  in.system_voltage = 7.0f;
  o                 = engine.cycle(in, 3000, 0, kPeak);
  TEST_ASSERT_TRUE(o.fan_must_cut);
  TEST_ASSERT_TRUE(o.humidifier_must_cut);
  engine.init();

  // Not what only concerns the heater: a heater fault on a unit with
  // tachometer leaves the fan, and the humidifier.
  in                  = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(engine.declare(ALARM_HEATER_FAULT, 1010));
  in.air_ok_ms = in.hmi_last_line_ms = 1010;
  o = engine.cycle(in, 1010, 0, kPeak);
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_HEATER_FAULT));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.humidifier_must_cut);
}

// The same rule as the humidifier (decided on 2026-12-13).
void test_what_stops_the_lamp(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.air_c       = 40.5f;
  AlarmOutputs o = engine.cycle(in, 2000, 0, kPeak);
  TEST_ASSERT_TRUE(o.lamp_must_cut);
  // It comes back by itself when the cut-out condition goes, although the
  // alarm stays latched (DIF-159).
  in.air_c = 30.0f;
  o        = engine.cycle(in, 2010, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_AIR_THERMAL_CUTOUT), o.latched);
  TEST_ASSERT_FALSE(o.lamp_must_cut);
  TEST_ASSERT_FALSE(o.humidifier_must_cut);
  engine.init();

  in            = alarmInputsAllWell(2000);
  in.skin_c     = 38.0f;
  in.skin_ok_ms = 2000;
  o             = engine.cycle(in, 2000, 0, kPeak);
  TEST_ASSERT_TRUE(o.lamp_must_cut);
  engine.init();

  run(1000);
  TEST_ASSERT_TRUE(engine.declare(ALARM_FAN_FAILURE, 1010));
  o = run(1010);
  TEST_ASSERT_TRUE(o.lamp_must_cut);
  engine.init();

  in                = alarmInputsAllWell(3000);
  in.system_voltage = 7.0f;
  o                 = engine.cycle(in, 3000, 0, kPeak);
  TEST_ASSERT_TRUE(o.lamp_must_cut);
  engine.init();

  // A heater fault on a unit with tachometer leaves the fan, and the lamp.
  in                  = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(engine.declare(ALARM_HEATER_FAULT, 1010));
  in.air_ok_ms = in.hmi_last_line_ms = 1010;
  o = engine.cycle(in, 1010, 0, kPeak);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.lamp_must_cut);
}

// The lamp fault is MEDIUM, as in the current firmware, and cuts nothing: not
// the heater, not the fan, not the lamp itself (cutting the lamp would hide
// the very fault it reports, and the alarm would go and come back for ever).
void test_lamp_fault_is_medium_and_cuts_nothing(void)
{
  AlarmInputs in = alarmInputsAllWell(2000);
  in.lamp_fault  = true;
  AlarmOutputs o = engine.cycle(in, 2000, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_PHOTO_LAMP_FAULT), o.bitmask);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_MEDIUM, o.audible_priority);
  TEST_ASSERT_FALSE(o.heater_must_cut || o.fan_must_cut || o.humidifier_must_cut);
  TEST_ASSERT_FALSE(o.lamp_must_cut);
  TEST_ASSERT_FALSE(o.blocks_control_start);

  // Not latched: it goes when the lamp draws current again.
  in = alarmInputsAllWell(2010);
  o  = engine.cycle(in, 2010, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_EQUAL_HEX32(0, o.latched);
}

void test_alarm_test_sequence(void)
{
  run(1000);
  TEST_ASSERT_TRUE(engine.startTest(1000));
  TEST_ASSERT_FALSE(engine.startTest(1001)); // already running
  AlarmOutputs o = run(1010);
  TEST_ASSERT_EQUAL_UINT8(ALARM_PRIORITY_LOW, o.test_priority);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask); // the test declares no condition

  // The three priorities in order, their bursts on the buzzer, then idle.
  int pulses[3] = {0, 0, 0};
  bool on = false;
  uint8_t last = ALARM_PRIORITY_LOW;
  uint32_t t = 1011;
  for (; t < 1000 + 10000; ++t) {
    o = run(t);
    if (!alarm_test_active()) {
      break;
    }
    const bool now_on = o.buzzer_duty > 0;
    if (o.test_priority == ALARM_TEST_IDLE) { // the silence between two bursts
      TEST_ASSERT_FALSE(now_on);
      on = false;
      continue;
    }
    TEST_ASSERT_TRUE(o.test_priority >= last); // never goes back
    last = o.test_priority;
    if (now_on && !on) {
      ++pulses[o.test_priority];
    }
    on = now_on;
  }
  TEST_ASSERT_EQUAL_UINT8(ALARM_TEST_IDLE, o.test_priority);
  TEST_ASSERT_EQUAL_INT(1, pulses[ALARM_PRIORITY_LOW]);
  TEST_ASSERT_EQUAL_INT(3, pulses[ALARM_PRIORITY_MEDIUM]);
  TEST_ASSERT_EQUAL_INT(10, pulses[ALARM_PRIORITY_HIGH]);
  TEST_ASSERT_EQUAL_UINT8(ALARM_PRIORITY_HIGH, last);
  const uint32_t total = ALARM_TEST_PHASE_MS_LOW + ALARM_TEST_GAP_MS + ALARM_TEST_PHASE_MS_MEDIUM +
                         ALARM_TEST_GAP_MS + ALARM_TEST_PHASE_MS_HIGH;
  TEST_ASSERT_UINT32_WITHIN(5, 1000 + total, t);
  TEST_ASSERT_EQUAL_size_t(0, alarm_history_count()); // and leaves no trace in the history
}

void test_alarm_test_never_plays_over_a_real_alarm(void)
{
  engine.force(ALARM_NOISE_HIGH, true);
  run(1000);
  TEST_ASSERT_FALSE(engine.startTest(1010)); // refused: something is being signalled
  engine.silence(ALARM_NOISE_HIGH, true, 1020);
  run(1030);
  TEST_ASSERT_FALSE(engine.startTest(1040)); // a silenced alarm is still an alarm
  engine.force(ALARM_NOISE_HIGH, false);
  run(1050);

  // A real alarm in the middle of a test ends the test at once.
  TEST_ASSERT_TRUE(engine.startTest(2000));
  AlarmOutputs o = run(2010);
  TEST_ASSERT_EQUAL_UINT8(ALARM_PRIORITY_LOW, o.test_priority);
  engine.force(ALARM_FAN_FAILURE, true);
  o = run(2020);
  TEST_ASSERT_EQUAL_UINT8(ALARM_TEST_IDLE, o.test_priority);
  TEST_ASSERT_TRUE(o.audio_required);
  TEST_ASSERT_EQUAL(ALARM_PRIORITY_HIGH, o.audible_priority);
}

void test_init_forgets_everything_but_the_history(void)
{
  engine.force(ALARM_FAN_FAILURE, true);
  run(1000);
  TEST_ASSERT_EQUAL_size_t(1, alarm_history_count());
  engine.init();
  const AlarmOutputs o = run(1010);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
  TEST_ASSERT_EQUAL_INT(0, o.event_count);
  TEST_ASSERT_EQUAL_size_t(1, alarm_history_count());
}

// --- declarations of the start-up test ---------------------------------------

void test_declared_fan_failure_stays_on_a_unit_without_tachometer(void)
{
  run(1000);
  TEST_ASSERT_TRUE(engine.declare(ALARM_FAN_FAILURE, 1010));
  AlarmOutputs o = run(1010);
  for (uint32_t t = 1020; t < 120000; t += 10) {
    o = run(t);
  }
  // Nothing can take it back: without a tachometer the fan check is silent.
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_FAN_FAILURE));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
}

// Finding PRB-52. In the current firmware the fan check withdraws the condition
// of a fan that is not energised, so what the start-up test declared on a
// unit with tachometer lasted one cycle. Here it stays until the fan is seen
// turning well.
void test_declared_fan_failure_stays_with_the_fan_off_until_it_is_seen_turning(void)
{
  AlarmInputs in      = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(engine.declare(ALARM_FAN_FAILURE, 1010));
  AlarmOutputs o = {};
  uint32_t t     = 1010;
  for (; t < 120000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_FAN_FAILURE));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
  // Ordered on and turning too slowly: it stays.
  for (; t < 150000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    in.fan_commanded = in.fan_energised = true;
    in.fan_rpm                          = 1500.0f;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_FAN_FAILURE));
  // Turning well, past its spin-up: withdrawn.
  for (; t < 180000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    in.fan_commanded = in.fan_energised = true;
    in.fan_rpm                          = 4000.0f;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_FALSE(o.bitmask & bit(ALARM_FAN_FAILURE));
  // From then on the fan check is the owner again: off means no failure.
  for (; t < 190000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_FALSE(o.bitmask & bit(ALARM_FAN_FAILURE));
}

// The failure the fan check itself finds still goes when the fan is switched
// off, as in the current firmware: an old one must not stay for ever.
void test_fan_failure_found_running_is_withdrawn_when_the_fan_is_off(void)
{
  AlarmInputs in = alarmInputsAllWell(1000);
  AlarmOutputs o = {};
  uint32_t t     = 1000;
  for (; t < 60000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    in.fan_commanded = in.fan_energised = true;
    in.fan_rpm                          = 0.0f;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_FAN_FAILURE));
  for (; t < 61000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_FALSE(o.bitmask & bit(ALARM_FAN_FAILURE));
}

void test_declared_blocked_outlet_stays_until_the_loop_measures(void)
{
  AlarmInputs in      = alarmInputsAllWell(1000);
  in.fan_has_feedback = true;
  engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(engine.declare(ALARM_AIR_OUTLET_BLOCKED, 1010));
  AlarmOutputs o = {};
  uint32_t t     = 1010;
  for (; t < 20000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_AIR_OUTLET_BLOCKED));
  // The fan runs, the loop closes with a normal duty: withdrawn.
  for (; t < 40000; t += 10) {
    in = alarmInputsAllWell(t);
    in.fan_has_feedback = true;
    in.fan_commanded    = true;
    in.fan_energised    = true;
    in.fan_loop_closed  = true;
    in.fan_rpm          = 4000.0f;
    in.fan_pid_output   = 130.0f;
    o = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_FALSE(o.bitmask & bit(ALARM_AIR_OUTLET_BLOCKED));
}

void test_declared_heater_fault_is_announced_latches_and_blocks_the_start(void)
{
  // Found on the bench (2026-12-14): the heater test failed with the heater
  // unplugged and nothing was announced, because only the two conditions of
  // the fan test were accepted.
  run(1000);
  TEST_ASSERT_TRUE(engine.declare(ALARM_HEATER_FAULT, 1010));
  AlarmOutputs o = run(1010);
  for (uint32_t t = 1020; t < 120000; t += 10) {
    o = run(t);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_HEATER_FAULT));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
}

void test_declared_stuck_heater_is_high_at_once_and_stops_everything(void)
{
  // Finding PRB-86: the actuators have opened their common enable. The fan is
  // stopped on purpose (no fan-failure alarm on top), and nothing may be
  // ordered on again.
  AlarmInputs in      = alarmInputsAllWell(1000);
  in.fan_has_feedback = true; // unlike the heater fault, the tachometer changes nothing
  engine.cycle(in, 1000, 0, kPeak);
  TEST_ASSERT_TRUE(engine.declare(ALARM_HEATER_STUCK_ON, 1010));
  in.air_ok_ms = in.hmi_last_line_ms = 1010;
  AlarmOutputs o = engine.cycle(in, 1010, 0, kPeak);
  // Announced in the same cycle: no delay.
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_HEATER_STUCK_ON), o.bitmask);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, o.audible_priority);
  TEST_ASSERT_TRUE(o.fan_must_cut);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.humidifier_must_cut);
  TEST_ASSERT_TRUE(o.lamp_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
  // It stays, and no reset takes it away: its condition never goes, so
  // there is nothing latched to reset.
  for (uint32_t t = 1020; t < 120000; t += 10) {
    in.air_ok_ms = in.hmi_last_line_ms = t;
    o = engine.cycle(in, t, 0, kPeak);
  }
  int refused = 0;
  TEST_ASSERT_EQUAL_INT(0, engine.resetLatched(ALARM_HEATER_STUCK_ON, 120000, &refused));
  in.air_ok_ms = in.hmi_last_line_ms = 120000;
  o = engine.cycle(in, 120000, 0, kPeak);
  TEST_ASSERT_EQUAL_HEX32(bit(ALARM_HEATER_STUCK_ON), o.bitmask);
  TEST_ASSERT_TRUE(o.fan_must_cut);
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_TRUE(o.blocks_control_start);
}

// Finding PRB-41: the heater is cut while its current monitor does not answer,
// and comes back by itself a minute after the monitor does.
void test_lost_heater_monitor_cuts_the_heater_and_gives_it_back(void)
{
  run(1000);
  AlarmOutputs o = {};
  for (uint32_t t = 1010; t < 120000; t += 10) {
    AlarmInputs in          = alarmInputsAllWell(t);
    in.heater_monitor_lost  = true;
    in.heater_monitor_fails = 10;
    o                       = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_HEATER_SENSOR_FAULT));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  TEST_ASSERT_FALSE(o.fan_must_cut);
  for (uint32_t t = 120000; t < 120000 + kHeaterMonitorRecoverHoldMs - 100; t += 10) {
    AlarmInputs in          = alarmInputsAllWell(t);
    in.heater_monitor_fails = 10;
    o                       = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_TRUE(o.bitmask & bit(ALARM_HEATER_SENSOR_FAULT));
  TEST_ASSERT_TRUE(o.heater_must_cut);
  for (uint32_t t = 120000 + kHeaterMonitorRecoverHoldMs - 100;
       t < 120000 + kHeaterMonitorRecoverHoldMs + 100; t += 10) {
    AlarmInputs in          = alarmInputsAllWell(t);
    in.heater_monitor_fails = 10;
    o                       = engine.cycle(in, t, 0, kPeak);
  }
  TEST_ASSERT_FALSE(o.bitmask & bit(ALARM_HEATER_SENSOR_FAULT));
  TEST_ASSERT_FALSE(o.heater_must_cut);
  TEST_ASSERT_EQUAL_HEX32(0, o.latched);
}

void test_only_what_a_start_up_test_can_find_is_declared(void)
{
  run(1000);
  TEST_ASSERT_FALSE(engine.declare(ALARM_AIR_THERMAL_CUTOUT, 1010));
  // Its own check declares and withdraws it (finding PRB-41).
  TEST_ASSERT_FALSE(engine.declare(ALARM_HEATER_SENSOR_FAULT, 1010));
  TEST_ASSERT_FALSE(engine.declare(ALARM_NONE, 1010));
  const AlarmOutputs o = run(1010);
  TEST_ASSERT_EQUAL_HEX32(0, o.bitmask);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_declared_fan_failure_stays_on_a_unit_without_tachometer);
  RUN_TEST(test_declared_fan_failure_stays_with_the_fan_off_until_it_is_seen_turning);
  RUN_TEST(test_fan_failure_found_running_is_withdrawn_when_the_fan_is_off);
  RUN_TEST(test_declared_blocked_outlet_stays_until_the_loop_measures);
  RUN_TEST(test_declared_heater_fault_is_announced_latches_and_blocks_the_start);
  RUN_TEST(test_declared_stuck_heater_is_high_at_once_and_stops_everything);
  RUN_TEST(test_lost_heater_monitor_cuts_the_heater_and_gives_it_back);
  RUN_TEST(test_only_what_a_start_up_test_can_find_is_declared);
  RUN_TEST(test_quiet_when_all_is_well);
  RUN_TEST(test_raise_and_clear_make_events_and_history);
  RUN_TEST(test_an_interrupted_therapy_is_told_until_it_is_reset);
  RUN_TEST(test_control_off_with_a_baby_is_told_until_it_is_reset);
  RUN_TEST(test_history_magnitude_out_of_range_is_kept_at_the_edge);
  RUN_TEST(test_history_without_clock);
  RUN_TEST(test_brief_condition_still_sounds_its_minimum_burst);
  RUN_TEST(test_buzzer_follows_the_audio);
  RUN_TEST(test_silence_one_condition);
  RUN_TEST(test_the_pause_ends_by_itself);
  RUN_TEST(test_silence_all_and_a_new_alarm_still_sounds);
  RUN_TEST(test_forced_condition_with_detector_keeps_its_pause);
  RUN_TEST(test_forced_condition_without_detector);
  RUN_TEST(test_forced_condition_with_detector_goes_back_to_the_truth);
  RUN_TEST(test_releasing_what_was_not_forced_does_nothing);
  RUN_TEST(test_heater_fault_latches_until_reset);
  RUN_TEST(test_heater_fault_with_tachometer_leaves_the_fan);
  RUN_TEST(test_undervoltage_cuts_the_fan_and_blocks_the_start);
  RUN_TEST(test_what_stops_the_humidifier);
  RUN_TEST(test_what_stops_the_lamp);
  RUN_TEST(test_lamp_fault_is_medium_and_cuts_nothing);
  RUN_TEST(test_alarm_test_sequence);
  RUN_TEST(test_alarm_test_never_plays_over_a_real_alarm);
  RUN_TEST(test_init_forgets_everything_but_the_history);
  return UNITY_END();
}
