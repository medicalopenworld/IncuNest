/*
 * Alarm buzzer of the motherBoard (step A5 of E1.2): a passive transducer on
 * IO1, driven with a 400 Hz square wave whose duty cycle sets the loudness.
 * As in the current firmware (initHardware.cpp, Buzzer.cpp): LEDC, 8 bits,
 * peak at 50 % (BUZZER_HALF_PWM = 127).
 *
 * One owner: the alarm task. Nothing else writes the buzzer.
 */
#pragma once

#include <cstdint>

// Peak duty: 50 % of the 8-bit PWM, the loudest the transducer is driven.
inline constexpr uint32_t kBuzzerPeakDuty = 127;

// Takes the pin for the PWM and leaves it silent. false if the PWM could not
// be configured: the unit then has no audible alarm from the motherBoard.
bool buzzerInit(void);

// 0 = silent, up to kBuzzerPeakDuty (clamped). Writes the PWM only when the
// value changes. Does nothing if buzzerInit() failed.
void buzzerSetDuty(uint32_t duty);

bool buzzerReady(void);
