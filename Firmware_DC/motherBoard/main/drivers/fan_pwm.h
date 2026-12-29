/*
 * The two PWM outputs of the fan (step B1 of E1.2).
 *
 *   FAN_CTL (IO11)  speed input of the fan of connector J5. OPEN DRAIN: the
 *                   line is pulled up to 5 V inside the fan, so the pin only
 *                   ever pulls it to ground or lets it go. Duty 0 holds it
 *                   low; duty 255 lets it go for good (full speed).
 *   FAN (IO12)      supply switch Q4, the FAN AUX terminals of J3, where the
 *                   units with a two-wire fan have it. Push-pull. Q4 has no
 *                   flyback diode (hardware CHANGELOG): the stored duty is
 *                   255, always on, and should stay there with a motor.
 *
 * 400 Hz and 8 bits, as the current firmware (FAN_PWM_FREQUENCY; finding PRB-48
 * on the 25 kHz its comment mentions). LEDC timer 3, channels 6 and 7: the
 * ones the Arduino core gives to FAN_CTL_PWM_CHANNEL and FAN_PWM_CHANNEL.
 *
 * Only the control task writes them (modules/actuators).
 */
#pragma once

#include <cstdint>

// Both outputs at duty 0, FAN_CTL in open drain. false, and the outputs are
// not usable, if the PWM could not be set up or FAN_CTL did not stay in open
// drain.
bool fanPwmInit(void);
bool fanPwmReady(void);

// Duties 0..255. 255 is "always on", as ledcWrite() of the Arduino core makes
// it (a plain 255 of 256 would leave a 10 us gap in every period).
void fanPwmWrite(uint32_t supply_duty, uint32_t ctl_duty);