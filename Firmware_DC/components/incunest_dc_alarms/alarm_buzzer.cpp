#include "alarm_buzzer.h"

#include "alarm_audio_pattern.h"
#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_test.h"

// --- The windows of Tables 3 and 4, checked when compiling --------------------
// This file sees at once the constants of the pattern, the minimum burst of
// 6.10 (alarm_machine.h) and the phases of the alarm test: checking them here
// keeps them from drifting apart, as they did once in the current firmware.
static_assert(ALARM_PULSE_SPACING_X_MS >= 50u && ALARM_PULSE_SPACING_X_MS <= 125u,
              "Table 3: x between 50 and 125 ms");
static_assert(ALARM_PULSE_SPACING_Y_MS >= 125u && ALARM_PULSE_SPACING_Y_MS <= 250u,
              "Table 3: y between 125 and 250 ms");
static_assert(ALARM_PULSE_MS >= 75u && ALARM_PULSE_MS <= 200u,
              "Table 4: HIGH priority pulse between 75 and 200 ms");
static_assert(ALARM_PULSE_MS >= 125u && ALARM_PULSE_MS <= 250u,
              "Table 4: MEDIUM/LOW priority pulse between 125 and 250 ms");
static_assert(ALARM_PULSE_RISE_MS * 10u >= ALARM_PULSE_MS &&
                  ALARM_PULSE_RISE_MS * 10u <= ALARM_PULSE_MS * 4u,
              "Table 4: rise time between 10 % and 40 % of the pulse");
static_assert(ALARM_PULSE_RISE_MS + ALARM_PULSE_FALL_MS < ALARM_PULSE_MS,
              "the ramps cannot take the whole pulse");
// Interval BETWEEN bursts = period - length of the burst.
static_assert(ALARM_BURST_PERIOD_MS_HIGH >= ALARM_BURST_LEN_MS_HIGH + 2500u &&
                  ALARM_BURST_PERIOD_MS_HIGH <= ALARM_BURST_LEN_MS_HIGH + 15000u,
              "Table 3: HIGH interburst interval between 2.5 s and 15 s");
static_assert(ALARM_BURST_PERIOD_MS_MEDIUM >= ALARM_BURST_LEN_MS_MEDIUM + 2500u &&
                  ALARM_BURST_PERIOD_MS_MEDIUM <= ALARM_BURST_LEN_MS_MEDIUM + 30000u,
              "Table 3: MEDIUM interburst interval between 2.5 s and 30 s");
static_assert(ALARM_BURST_PERIOD_MS_LOW > ALARM_PULSE_MS + 15000u,
              "Table 3: LOW interburst interval above 15 s");
static_assert(ALARM_BURST_PERIOD_MS_MEDIUM - ALARM_BURST_LEN_MS_MEDIUM >=
                  ALARM_BURST_PERIOD_MS_HIGH - ALARM_BURST_LEN_MS_HIGH,
              "Table 3: the MEDIUM interval cannot be shorter than the HIGH one");
static_assert(ALARM_BURST_PERIOD_MS_LOW - ALARM_PULSE_MS >=
                  ALARM_BURST_PERIOD_MS_MEDIUM - ALARM_BURST_LEN_MS_MEDIUM,
              "Table 3: the LOW interval cannot be shorter than the MEDIUM one");
static_assert(ALARM_PULSE_SPACING_Y_MS >= ALARM_PULSE_SPACING_X_MS,
              "Table 3: MEDIUM spacing not below the HIGH one");
// 6.10: half a burst in HIGH, a whole burst in MEDIUM.
static_assert(ALARM_MIN_BURST_MS_HIGH >=
                  (ALARM_BURST_PULSES_HIGH / 2u) * ALARM_PULSE_MS +
                      (ALARM_BURST_PULSES_HIGH / 2u - 1u) * ALARM_PULSE_SPACING_X_MS,
              "6.10: ALARM_MIN_BURST_MS_HIGH does not cover half a burst");
static_assert(ALARM_MIN_BURST_MS_MEDIUM >= ALARM_BURST_LEN_MS_MEDIUM,
              "6.10: ALARM_MIN_BURST_MS_MEDIUM does not cover the whole burst");
// 201.12.3.105: each phase of the alarm test lasts longer than its burst.
static_assert(ALARM_TEST_PHASE_MS_LOW > ALARM_PULSE_MS, "the test cuts the LOW burst");
static_assert(ALARM_TEST_PHASE_MS_MEDIUM > ALARM_BURST_LEN_MS_MEDIUM,
              "the test cuts the MEDIUM burst");
static_assert(ALARM_TEST_PHASE_MS_HIGH > ALARM_BURST_LEN_MS_HIGH, "the test cuts the HIGH burst");

int32_t alarmPulseElapsedMs(uint32_t elapsed_in_burst_ms, AlarmPriority priority)
{
  uint32_t pulses  = ALARM_BURST_PULSES_HIGH;
  uint32_t spacing = ALARM_PULSE_SPACING_X_MS;
  bool split       = true; // the 2x + y gap after the fifth pulse, HIGH only
  if (priority == ALARM_PRIORITY_LOW) {
    pulses  = ALARM_BURST_PULSES_LOW;
    spacing = 0u;
    split   = false;
  } else if (priority == ALARM_PRIORITY_MEDIUM) {
    pulses  = ALARM_BURST_PULSES_MEDIUM;
    spacing = ALARM_PULSE_SPACING_Y_MS;
    split   = false;
  }
  // Pulse by pulse, as alarm_audio_pulse_on(): the host test checks that both
  // agree at every millisecond of a period.
  uint32_t cursor = 0u;
  for (uint32_t i = 0u; i < pulses; ++i) {
    if (elapsed_in_burst_ms < cursor) {
      return -1;
    }
    if (elapsed_in_burst_ms < cursor + ALARM_PULSE_MS) {
      return static_cast<int32_t>(elapsed_in_burst_ms - cursor);
    }
    cursor += ALARM_PULSE_MS;
    cursor += (split && i == 4u) ? ALARM_GROUP_GAP_MS : spacing;
  }
  return -1;
}

uint32_t alarmPulseAmplitude(uint32_t elapsed_in_pulse_ms, uint32_t peak)
{
  if (elapsed_in_pulse_ms >= ALARM_PULSE_MS) {
    return 0u;
  }
  if (elapsed_in_pulse_ms < ALARM_PULSE_RISE_MS) {
    return (peak * elapsed_in_pulse_ms) / ALARM_PULSE_RISE_MS;
  }
  if (elapsed_in_pulse_ms + ALARM_PULSE_FALL_MS >= ALARM_PULSE_MS) {
    return (peak * (ALARM_PULSE_MS - elapsed_in_pulse_ms)) / ALARM_PULSE_FALL_MS;
  }
  return peak;
}

uint32_t AlarmBuzzer::update(bool audio_required, AlarmPriority priority, uint32_t now_ms,
                             uint32_t peak)
{
  if (!audio_required) {
    was_required_  = false;
    last_priority_ = priority;
    return 0u;
  }
  // Audio newly required, or another priority while sounding: the burst of
  // that priority starts NOW. The silence between bursts separates successive
  // bursts of a pattern that is already sounding, never the first one.
  if (!was_required_ || priority != last_priority_) {
    burst_start_ms_ = now_ms;
  }
  was_required_  = true;
  last_priority_ = priority;

  const uint32_t period = alarm_audio_burst_period_ms(priority);
  uint32_t elapsed      = now_ms - burst_start_ms_;
  if (elapsed >= period) {
    // Keep the start close to now: an alarm that sounds for weeks must not
    // see the 32-bit clock wrap between the start and now.
    burst_start_ms_ += (elapsed / period) * period;
    elapsed = now_ms - burst_start_ms_;
  }
  const int32_t in_pulse = alarmPulseElapsedMs(elapsed, priority);
  return (in_pulse < 0) ? 0u : alarmPulseAmplitude(static_cast<uint32_t>(in_pulse), peak);
}
