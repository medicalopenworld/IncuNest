/*
 * Sound of the alarms on the buzzer of the motherBoard: which PWM duty the
 * passive buzzer gets at each instant. Pure logic, the caller writes the duty.
 *
 * Governed by state, not by events (IEC 60601-1-8 6.10: the sound of an alarm
 * only stops by an action of the operator). While audio is required the burst
 * repeats for ever; when audio starts to be required, or the priority
 * changes, a burst of the new priority starts at once.
 *
 * The pattern is the shared one of alarm_audio_pattern.h (Tables 3 and 4 of
 * IEC 60601-1-8), with bursts one period apart counted from the START of each
 * burst. That is what the display does with its own buzzer and what the
 * documents of the current firmware state; the buzzer of its motherBoard
 * leaves one period plus one gap after the END of each burst instead (12.8 s,
 * 26.05 s and 30.35 s between starts, for 10 s, 25 s and 30 s documented):
 * finding PRB-43 of the register. Here both buzzers follow the same rhythm.
 */
#pragma once

#include <cstdint>

#include "alarm_ids.h"

// Time into the pulse that is sounding `elapsed_in_burst_ms` after the start
// of a burst, or -1 in a gap or after the last pulse.
int32_t alarmPulseElapsedMs(uint32_t elapsed_in_burst_ms, AlarmPriority priority);

// Duty of a pulse `elapsed_in_pulse_ms` after its start: rise and fall ramps
// of ALARM_PULSE_RISE_MS / ALARM_PULSE_FALL_MS (Table 4) up to `peak`. The
// duty of the PWM is the only handle on the amplitude of a passive buzzer;
// the real acoustic rise time is that of the transducer and has to be
// measured with a microphone to claim compliance.
uint32_t alarmPulseAmplitude(uint32_t elapsed_in_pulse_ms, uint32_t peak);

class AlarmBuzzer {
 public:
  // Duty for this instant, 0..peak. Call every few milliseconds.
  uint32_t update(bool audio_required, AlarmPriority priority, uint32_t now_ms, uint32_t peak);

 private:
  bool was_required_           = false;
  AlarmPriority last_priority_ = ALARM_PRIORITY_LOW;
  uint32_t burst_start_ms_     = 0;
};
