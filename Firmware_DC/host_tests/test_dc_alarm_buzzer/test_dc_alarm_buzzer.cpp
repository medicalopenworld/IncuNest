// Sound of the alarms on the buzzer of the motherBoard (alarm_buzzer.h).
#include <unity.h>

#include "alarm_audio_pattern.h"
#include "alarm_buzzer.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr uint32_t kPeak = 127;

// Number of pulses that START in [from, to), stepping 1 ms.
int pulsesStarted(AlarmBuzzer &b, AlarmPriority p, uint32_t from, uint32_t to, bool *was_on)
{
  int n = 0;
  for (uint32_t t = from; t != to; ++t) {
    // The first millisecond of a pulse has duty 0 (bottom of the ramp): a
    // pulse is "on" from the pattern's point of view, not from the duty's.
    const bool on = b.update(true, p, t, kPeak) > 0;
    if (on && !*was_on) {
      ++n;
    }
    *was_on = on;
  }
  return n;
}

} // namespace

void test_same_pattern_as_the_shared_one(void)
{
  // alarm_audio_pulse_on() is what the display uses for its own buzzer: both
  // must say "on" at exactly the same milliseconds of a burst.
  const AlarmPriority all[] = {ALARM_PRIORITY_LOW, ALARM_PRIORITY_MEDIUM, ALARM_PRIORITY_HIGH};
  for (AlarmPriority p : all) {
    const uint32_t period = alarm_audio_burst_period_ms(p);
    for (uint32_t ms = 0; ms < period; ++ms) {
      const bool mine   = alarmPulseElapsedMs(ms, p) >= 0;
      const bool shared = alarm_audio_pulse_on(ms, p);
      if (mine != shared) {
        TEST_FAIL_MESSAGE("pulse schedule differs from alarm_audio_pulse_on()");
      }
    }
  }
}

void test_pulse_positions_of_a_high_burst(void)
{
  // 3 + 2, a pause, 3 + 2 pulses of 150 ms (Table 3, finding PRB-90): 100 ms
  // apart, 350 ms after the third and the eighth, 700 ms between the halves.
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(0, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(149, alarmPulseElapsedMs(149, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(150, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(250, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(500, ALARM_PRIORITY_HIGH)); // third
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(750, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(999, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(1000, ALARM_PRIORITY_HIGH)); // fourth
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(1250, ALARM_PRIORITY_HIGH)); // fifth
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(1400, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(2099, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(2100, ALARM_PRIORITY_HIGH)); // sixth
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(2600, ALARM_PRIORITY_HIGH)); // eighth
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(3099, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(0, alarmPulseElapsedMs(3100, ALARM_PRIORITY_HIGH)); // ninth
  TEST_ASSERT_EQUAL_INT32(149, alarmPulseElapsedMs(3499, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_INT32(-1, alarmPulseElapsedMs(3500, ALARM_PRIORITY_HIGH));
}

void test_ramps(void)
{
  TEST_ASSERT_EQUAL_UINT32(0, alarmPulseAmplitude(0, kPeak));
  TEST_ASSERT_EQUAL_UINT32(kPeak / 2, alarmPulseAmplitude(15, kPeak));
  TEST_ASSERT_EQUAL_UINT32(kPeak, alarmPulseAmplitude(30, kPeak));
  TEST_ASSERT_EQUAL_UINT32(kPeak, alarmPulseAmplitude(119, kPeak));
  TEST_ASSERT_EQUAL_UINT32(kPeak, alarmPulseAmplitude(120, kPeak));
  TEST_ASSERT_EQUAL_UINT32(kPeak / 2, alarmPulseAmplitude(135, kPeak));
  TEST_ASSERT_TRUE(alarmPulseAmplitude(149, kPeak) > 0);
  TEST_ASSERT_EQUAL_UINT32(0, alarmPulseAmplitude(150, kPeak));
  // Never above the peak, and monotonic on each ramp.
  for (uint32_t ms = 1; ms < 30; ++ms) {
    TEST_ASSERT_TRUE(alarmPulseAmplitude(ms, kPeak) >= alarmPulseAmplitude(ms - 1, kPeak));
  }
  for (uint32_t ms = 121; ms < 150; ++ms) {
    TEST_ASSERT_TRUE(alarmPulseAmplitude(ms, kPeak) <= alarmPulseAmplitude(ms - 1, kPeak));
  }
}

void test_silent_when_not_required(void)
{
  AlarmBuzzer b;
  for (uint32_t t = 0; t < 40000; t += 7) {
    TEST_ASSERT_EQUAL_UINT32(0, b.update(false, ALARM_PRIORITY_HIGH, t, kPeak));
  }
}

void test_bursts_repeat_for_ever_one_period_apart(void)
{
  struct Case {
    AlarmPriority priority;
    int pulses;
    uint32_t period;
  };
  const Case cases[] = {{ALARM_PRIORITY_HIGH, 10, 10000},
                        {ALARM_PRIORITY_MEDIUM, 3, 25000},
                        {ALARM_PRIORITY_LOW, 1, 30000}};
  for (const Case &c : cases) {
    AlarmBuzzer b;
    bool on = false;
    const uint32_t t0 = 123456;
    for (int burst = 0; burst < 4; ++burst) {
      const uint32_t from = t0 + static_cast<uint32_t>(burst) * c.period;
      // The whole burst is inside the first 3.6 s of each period...
      TEST_ASSERT_EQUAL_INT(c.pulses, pulsesStarted(b, c.priority, from, from + 3600, &on));
      // ... and the rest of the period is silence.
      TEST_ASSERT_EQUAL_INT(0, pulsesStarted(b, c.priority, from + 3600, from + c.period, &on));
    }
  }
}

void test_the_burst_starts_at_once(void)
{
  AlarmBuzzer b;
  TEST_ASSERT_EQUAL_UINT32(0, b.update(false, ALARM_PRIORITY_LOW, 5000, kPeak));
  b.update(true, ALARM_PRIORITY_MEDIUM, 5001, kPeak); // millisecond 0 of the ramp
  TEST_ASSERT_TRUE(b.update(true, ALARM_PRIORITY_MEDIUM, 5002, kPeak) > 0);
  TEST_ASSERT_EQUAL_UINT32(kPeak, b.update(true, ALARM_PRIORITY_MEDIUM, 5001 + 60, kPeak));
}

void test_a_change_of_priority_starts_its_burst_at_once(void)
{
  AlarmBuzzer b;
  b.update(true, ALARM_PRIORITY_LOW, 1000, kPeak);
  // Ten seconds into the 30 s of silence of the LOW pattern a HIGH appears.
  TEST_ASSERT_EQUAL_UINT32(0, b.update(true, ALARM_PRIORITY_LOW, 11000, kPeak));
  b.update(true, ALARM_PRIORITY_HIGH, 11001, kPeak);
  TEST_ASSERT_EQUAL_UINT32(kPeak, b.update(true, ALARM_PRIORITY_HIGH, 11001 + 60, kPeak));
  bool on = true;
  // The rest of the ten pulses of the HIGH burst follow (the first has started).
  TEST_ASSERT_EQUAL_INT(9, pulsesStarted(b, ALARM_PRIORITY_HIGH, 11001 + 61, 11001 + 3600, &on));
}

void test_silence_and_back_starts_a_new_burst(void)
{
  AlarmBuzzer b;
  b.update(true, ALARM_PRIORITY_MEDIUM, 1000, kPeak);
  b.update(false, ALARM_PRIORITY_MEDIUM, 1100, kPeak); // silenced in mid pulse
  TEST_ASSERT_EQUAL_UINT32(0, b.update(false, ALARM_PRIORITY_MEDIUM, 1200, kPeak));
  bool on = false;
  TEST_ASSERT_EQUAL_INT(3, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, 2000, 3000, &on));
}

void test_survives_the_wrap_of_the_clock(void)
{
  AlarmBuzzer b;
  bool on = false;
  const uint32_t t0 = 0xFFFFFFFFu - 40000u; // the clock wraps during the second period
  TEST_ASSERT_EQUAL_INT(3, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, t0, t0 + 3000, &on));
  TEST_ASSERT_EQUAL_INT(0, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, t0 + 3000, t0 + 25000, &on));
  TEST_ASSERT_EQUAL_INT(3, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, t0 + 25000, t0 + 28000, &on));
  TEST_ASSERT_EQUAL_INT(0, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, t0 + 28000, t0 + 50000, &on));
  TEST_ASSERT_EQUAL_INT(3, pulsesStarted(b, ALARM_PRIORITY_MEDIUM, t0 + 50000, t0 + 53000, &on));
}

void test_sparse_calls_keep_the_rhythm(void)
{
  // Called every 10 ms instead of every millisecond: same bursts.
  AlarmBuzzer b;
  int pulses = 0;
  bool on = false;
  for (uint32_t t = 0; t < 20000; t += 10) {
    const bool now_on = b.update(true, ALARM_PRIORITY_HIGH, t, kPeak) > 0;
    if (now_on && !on) {
      ++pulses;
    }
    on = now_on;
  }
  TEST_ASSERT_EQUAL_INT(20, pulses);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_same_pattern_as_the_shared_one);
  RUN_TEST(test_pulse_positions_of_a_high_burst);
  RUN_TEST(test_ramps);
  RUN_TEST(test_silent_when_not_required);
  RUN_TEST(test_bursts_repeat_for_ever_one_period_apart);
  RUN_TEST(test_the_burst_starts_at_once);
  RUN_TEST(test_a_change_of_priority_starts_its_burst_at_once);
  RUN_TEST(test_silence_and_back_starts_a_new_burst);
  RUN_TEST(test_survives_the_wrap_of_the_clock);
  RUN_TEST(test_sparse_calls_keep_the_rhythm);
  return UNITY_END();
}
