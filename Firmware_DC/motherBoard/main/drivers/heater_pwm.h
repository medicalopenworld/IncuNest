/*
 * The PWM output of the heater (step B2 of E1.2).
 *
 *   HEATER (IO45)  gate of the switch of the heater (Q2, low side). Push-pull.
 *                  The heater takes its 12 V from the common enable of the
 *                  actuators, so it only heats with that enable up.
 *
 * 400 Hz and 8 bits, as the current firmware (HEATER_PWM_FREQUENCY). LEDC
 * timer 1, channel 2: the ones the Arduino core gives to HEATER_PWM_CHANNEL.
 *
 * The pad keeps its input on, so the control task can read back that the pin
 * is low whenever it has written 0.
 *
 * Only the control task writes it (modules/actuators).
 */
#pragma once

#include <cstdint>

// Output at duty 0. false, and the output is not usable, if the PWM could not
// be set up, the pad cannot be read back or it does not read low.
bool heaterPwmInit(void);
bool heaterPwmReady(void);

// Duty 0..255. 255 is "always on", as ledcWrite() of the Arduino core makes it.
void heaterPwmWrite(uint32_t duty);

// The output low at once and not usable any more: before a restart, since a
// software reset leaves the PWM running as it was until the next start-up.
void heaterPwmForceOff(void);

// Level of the pad now. Only meaningful with duty 0 or 255.
int heaterPwmPinLevel(void);