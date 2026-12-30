#include "alarm_audio_pattern.h"

uint32_t alarm_audio_burst_period_ms(int priority) {
  switch (priority) {
  case ALARM_PRIORITY_LOW:
    return ALARM_BURST_PERIOD_MS_LOW;
  case ALARM_PRIORITY_MEDIUM:
    return ALARM_BURST_PERIOD_MS_MEDIUM;
  default:
    // Prioridad no reconocida -> ALTA. Misma eleccion que alarm_priority():
    // sobreestimar la urgencia de algo que no se entiende es lo seguro.
    return ALARM_BURST_PERIOD_MS_HIGH;
  }
}

uint32_t alarm_audio_gap_after_ms(uint32_t pulse_index, int priority) {
  switch (priority) {
  case ALARM_PRIORITY_LOW:
    return 0u; // a single pulse
  case ALARM_PRIORITY_MEDIUM:
    return ALARM_PULSE_SPACING_Y_MS;
  default:
    // HIGH, Table 3: x, x, 2x + td, x, [0.35 s .. 1.30 s], x, x, 2x + td, x.
    if (pulse_index == 4u) {
      return ALARM_GROUP_GAP_MS;
    }
    if (pulse_index == 2u || pulse_index == 7u) {
      return ALARM_TRIPLET_GAP_MS;
    }
    return ALARM_PULSE_SPACING_X_MS;
  }
}

bool alarm_audio_pulse_on(uint32_t elapsed_ms, int priority) {
  uint32_t pulses;
  switch (priority) {
  case ALARM_PRIORITY_LOW:
    pulses = ALARM_BURST_PULSES_LOW;
    break;
  case ALARM_PRIORITY_MEDIUM:
    pulses = ALARM_BURST_PULSES_MEDIUM;
    break;
  default:
    pulses = ALARM_BURST_PULSES_HIGH;
    break;
  }

  // The burst is walked pulse by pulse instead of with a closed formula: the
  // HIGH burst is not periodic (finding PRB-90: its gaps are x, x, 2x + td, x,
  // a longer pause, and the same again). Ten iterations at most, no division.
  uint32_t cursor = 0u;
  for (uint32_t i = 0u; i < pulses; ++i) {
    if (elapsed_ms < cursor) {
      return false; // in the gap before this pulse
    }
    if (elapsed_ms < cursor + ALARM_PULSE_MS) {
      return true;
    }
    cursor += ALARM_PULSE_MS + alarm_audio_gap_after_ms(i, priority);
  }

  // Past the burst: silence until the caller starts the count again. This
  // silence is part of the pattern: it is what separates the bursts in Table
  // 3, and on the display it is also what keeps its buzzer from covering a
  // HIGH alarm of the board.
  return false;
}
