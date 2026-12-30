#include "alarm_engine.h"

#include <cstdint>

#include "alarm_policy.h"
#include "modules/control/alarm_history.h"
#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_test.h"

namespace {

bool signalling(AlarmId id) { return alarm_machine_state(id) != ALARM_STATE_INACTIVE; }

// The condition is there now: a latched alarm whose cause has gone is still
// signalled, but what it cut comes back (the thermal cut-outs, DIF-159).
bool presentNow(AlarmId id) { return signalling(id) && !alarm_machine_is_latched(id); }

// Hundredths in 16 bits, kept inside what they hold: a float outside the
// range of the integer is undefined behaviour in the cast (finding PRB-136). A
// value that is not a number gives 0, which the display shows empty.
int16_t centi(float value)
{
  const float scaled = value * 100.0f;
  if (!(scaled == scaled)) { // NaN
    return 0;
  }
  if (scaled >= 32767.0f) {
    return INT16_MAX;
  }
  if (scaled <= -32768.0f) {
    return INT16_MIN;
  }
  return static_cast<int16_t>(scaled);
}

// 6.12.2 recommends logging the alarm limit in force when the operator can
// adjust it, and the value that triggered the condition. Conditions without a
// magnitude give 0/0, which the display shows empty.
void magnitudes(AlarmId id, const AlarmInputs &in, int16_t *limit_centi, int16_t *value_centi)
{
  float limit = 0.0f, value = 0.0f;
  switch (id) {
    case ALARM_AIR_THERMAL_CUTOUT:
      limit = in.air_cutout_c;
      value = airCutoutTemperature(in);
      break;
    case ALARM_SKIN_THERMAL_CUTOUT:
      limit = in.skin_cutout_c;
      value = in.skin_c;
      break;
    case ALARM_AIR_TEMP_DEVIATION_HIGH:
    case ALARM_AIR_TEMP_DEVIATION_LOW:
      limit = in.desired_temperature_c;
      value = in.air_c;
      break;
    case ALARM_SKIN_TEMP_DEVIATION_HIGH:
    case ALARM_SKIN_TEMP_DEVIATION_LOW:
      limit = in.desired_temperature_c;
      value = in.skin_c;
      break;
    case ALARM_HUMIDITY_DEVIATION:
      limit = in.desired_humidity_pct;
      value = in.humidity_pct;
      break;
    default:
      break;
  }
  *limit_centi = centi(limit);
  *value_centi = centi(value);
}

} // namespace

void AlarmEngine::init()
{
  alarm_machine_init();
  alarm_test_init();
  detectors_.reset();
  buzzer_        = AlarmBuzzer();
  forced_        = 0;
  release_       = 0;
  previous_mask_ = 0;
}

bool AlarmEngine::declare(AlarmId id, uint32_t now_ms)
{
  // The fan test finds the first two; the heater test, a heater that takes
  // no current (or too much). The control task of the actuators finds a
  // heater that takes current while it is ordered off (finding PRB-86).
  // The current monitor that stopped answering is not declared any more: it
  // has its own check, which also withdraws it (finding PRB-41).
  if (id == ALARM_THERAPY_INTERRUPTED || id == ALARM_BABY_CONTROL_OFF) {
    // A notice told once, not a condition that lasts (finding PRB-78, and the
    // temperature control off with a registered baby): declared and
    // withdrawn at once, it stays signalled because it latches, and the
    // manual reset of the display takes it away.
    alarm_machine_condition(id, true, now_ms);
    alarm_machine_condition(id, false, now_ms);
    return true;
  }
  if (id != ALARM_FAN_FAILURE && id != ALARM_AIR_OUTLET_BLOCKED && id != ALARM_HEATER_FAULT &&
      id != ALARM_HEATER_STUCK_ON) {
    return false;
  }
  if (id == ALARM_FAN_FAILURE) {
    detectors_.testFoundFanFailure();
  }
  alarm_machine_condition(id, true, now_ms);
  return true;
}

void AlarmEngine::force(AlarmId id, bool on)
{
  if (id <= ALARM_NONE || id >= ALARM_COUNT) {
    return;
  }
  const uint32_t bit = 1u << id;
  if (on) {
    forced_ |= bit;
    release_ &= ~bit;
  } else if (forced_ & bit) {
    forced_ &= ~bit;
    release_ |= bit;
  }
}

int AlarmEngine::silence(AlarmId id, bool on, uint32_t now_ms)
{
  if (on) {
    alarm_machine_silence(id, ALARM_AUDIO_PAUSE_MS, now_ms);
  } else {
    alarm_machine_unsilence(id, now_ms);
  }
  return static_cast<int>(alarm_machine_state(id));
}

void AlarmEngine::silenceAll(uint32_t now_ms)
{
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    alarm_machine_silence(static_cast<AlarmId>(i), ALARM_AUDIO_PAUSE_MS, now_ms);
  }
}

int AlarmEngine::resetLatched(AlarmId id, uint32_t now_ms, int *refused)
{
  const bool one = (id > ALARM_NONE && id < ALARM_COUNT);
  int done = 0, no = 0;
  for (int a = ALARM_NONE + 1; a < ALARM_COUNT; ++a) {
    if (one && a != id) {
      continue;
    }
    if (!alarm_machine_is_latched(static_cast<AlarmId>(a))) {
      continue; // not waiting for a reset
    }
    // The machine refuses what does not apply; the policy lives there only.
    if (alarm_machine_reset(static_cast<AlarmId>(a), now_ms)) {
      ++done;
    } else {
      ++no;
    }
  }
  if (refused != nullptr) {
    *refused = no;
  }
  return done;
}

bool AlarmEngine::startTest(uint32_t now_ms)
{
  // A test must never play over a real alarm: the operator could no longer
  // tell what is sounding (6.3.2.2.2).
  if (alarm_machine_any_signalling()) {
    return false;
  }
  return alarm_test_start(now_ms);
}

// The machine is a state, not a stream of events; the display and the history
// want events. Comparing the mask with that of the previous cycle rebuilds
// them, and this is the only place that sees a TRANSITION: a detector declares
// the same condition every cycle.
void AlarmEngine::publish(const AlarmInputs &in, uint32_t now_epoch, AlarmOutputs *out)
{
  const uint32_t mask    = alarm_machine_bitmask();
  const uint32_t changed = mask ^ previous_mask_;
  out->event_count   = 0;
  out->history_dirty = false;
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (!(changed & (1u << i))) {
      continue;
    }
    const AlarmId id  = static_cast<AlarmId>(i);
    const bool active = (mask & (1u << i)) != 0;
    out->events[out->event_count++] = AlarmEvent{id, active};
    if (active) {
      int16_t limit_centi = 0, value_centi = 0;
      magnitudes(id, in, &limit_centi, &value_centi);
      alarm_history_record_raise(id, static_cast<uint8_t>(alarm_priority(id)), now_epoch,
                                 limit_centi, value_centi);
      out->history_dirty = true;
    } else if (alarm_history_record_clear(id, now_epoch)) {
      out->history_dirty = true;
    }
  }
  previous_mask_ = mask;
}

AlarmOutputs AlarmEngine::cycle(const AlarmInputs &in, uint32_t now_ms, uint32_t now_epoch,
                                uint32_t buzzer_peak)
{
  // A forced condition that was released is withdrawn once, BEFORE the
  // detectors: the one that has a detector gets its real state back in this
  // same cycle, the one that has none stays withdrawn.
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (release_ & (1u << i)) {
      alarm_machine_condition(static_cast<AlarmId>(i), false, now_ms);
    }
  }
  release_ = 0;

  detectors_.hold(forced_);
  detectors_.update(in, now_ms);

  // Forced after every detector and before the tick: what is forced wins over
  // what is measured, with the timers and policies of production.
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (forced_ & (1u << i)) {
      alarm_machine_condition(static_cast<AlarmId>(i), true, now_ms);
    }
  }

  // The tick is what turns PENDING into ACTIVE and ends the audio pauses.
  alarm_machine_tick(now_ms);
  alarm_test_tick(now_ms);

  AlarmOutputs out = {};
  publish(in, now_epoch, &out);

  out.bitmask  = alarm_machine_bitmask();
  out.silenced = alarm_machine_silenced_bitmask();
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (out.bitmask & (1u << i)) {
      ++out.count;
    }
    if (alarm_machine_is_latched(static_cast<AlarmId>(i))) {
      out.latched |= (1u << i);
    }
  }
  out.any_silenceable = alarm_machine_any_silenceable();
  out.silence_left_ms = alarm_machine_silence_remaining_ms(now_ms);

  // A heater on by itself has made the actuators open their common enable
  // (finding PRB-86): the fan is stopped on purpose, with everything else.
  out.fan_must_cut    = signalling(ALARM_SUPPLY_UNDERVOLTAGE) ||
                        signalling(ALARM_HEATER_STUCK_ON) ||
                        (signalling(ALARM_HEATER_FAULT) && !in.fan_has_feedback);
  // Whatever takes the fan down takes the heater down too: no heat without
  // air moving (IEC 60601-2-19, 201.12.3.101). The current firmware cuts the
  // fan on undervoltage and leaves the heater on (finding PRB-01); with the
  // fan cut on purpose, the fan-failure alarm does not come either.
  out.heater_must_cut = alarm_machine_heater_must_cut() || out.fan_must_cut;
  out.humidifier_must_cut = out.fan_must_cut || signalling(ALARM_FAN_FAILURE) ||
                            presentNow(ALARM_AIR_THERMAL_CUTOUT) ||
                            presentNow(ALARM_SKIN_THERMAL_CUTOUT);
  out.lamp_must_cut        = out.humidifier_must_cut;
  out.blocks_control_start = signalling(ALARM_HEATER_FAULT) || signalling(ALARM_FAN_FAILURE) ||
                             signalling(ALARM_SUPPLY_UNDERVOLTAGE) ||
                             signalling(ALARM_HEATER_STUCK_ON);

  // Sound. A real alarm cancels the test at once: any_signalling() and not
  // audio_required(), because a silenced or pending condition is still a real
  // alarm in progress. The audible priority leaves out what the operator
  // silenced: a silenced HIGH with a LOW still active must sound as LOW.
  if (alarm_machine_any_signalling()) {
    alarm_test_abort();
  }
  if (alarm_test_active()) {
    // Between two bursts of the test there is no priority (ALARM_TEST_IDLE).
    out.audio_required   = alarm_test_audio_required();
    out.audible_priority = out.audio_required ? static_cast<AlarmPriority>(alarm_test_priority())
                                              : ALARM_PRIORITY_LOW;
  } else {
    out.audio_required   = alarm_machine_audio_required();
    out.audible_priority = alarm_machine_audible_priority();
  }
  out.test_priority = alarm_test_priority();
  out.buzzer_duty   = buzzer_.update(out.audio_required, out.audible_priority, now_ms, buzzer_peak);
  return out;
}
