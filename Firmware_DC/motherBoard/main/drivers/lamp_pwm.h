/*
 * The PWM output of the phototherapy lamp (step B4 of E1.2).
 *
 *   PHOTOTHERAPY (IO13)  dimming input of the driver of the lamp. Push-pull.
 *                        The lamp takes its supply from the common enable of
 *                        the actuators, so it only lights with that enable up.
 *
 * 10 kHz and 8 bits, as the current firmware (PHOTOTHERAPY_PWM_FREQUENCY).
 * LEDC timer 2, channel 4: the channel the current firmware uses
 * (PHOTOTHERAPY_PWM_CHANNEL). The duty is written at once, never faded: no
 * fade service is installed, since its interrupt would run from flash.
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
bool lampPwmInit(void);
bool lampPwmReady(void);

// Duty 0..255. 255 is "always on", as ledcWrite() of the Arduino core makes it.
void lampPwmWrite(uint32_t duty);

// The output low at once and not usable any more: before a restart, since a
// software reset leaves the PWM running as it was until the next start-up.
void lampPwmForceOff(void);

// Level of the pad now. Only meaningful with duty 0 or 255.
int lampPwmPinLevel(void);