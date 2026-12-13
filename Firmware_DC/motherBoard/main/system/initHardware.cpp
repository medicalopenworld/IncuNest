#include "system/initHardware.h"

#include "config/board.h"
#include "system/board_gpio.h"

void powerLatch(void) { boardGpioOutput(PWR_EN, true); }

void initGPIO(void)
{
  // Actuators: all active high, all off. The common enable goes first.
  // Readable: the control task checks the real level of these pins before it
  // raises the common enable (modules/actuators).
  boardGpioOutputReadable(ACTUATORS_EN, false);
  boardGpioOutputReadable(HEATER, false);
  boardGpioOutput(FAN, false);
  boardGpioOutputReadable(PHOTOTHERAPY, false);
  // Humidifier off before the 5 V rail comes up. Readable, for the bench to
  // see the real level of its supply switch.
  boardGpioOutputReadable(USB_EN, false);
  boardGpioOutput(BUZZER, false);
  // FAN_CTL (fan PWM input) is left untouched here: the fan has no supply
  // while ACTUATORS_EN is LOW, and the line is pulled up to 5 V inside the
  // fan, so it must never be driven push-pull. fanPwmInit() makes it an
  // open-drain PWM output.

  // AFE4490 held in power-down until the pulse oximetry stage (E1.2).
  boardGpioOutput(AFE44XX_PWDN_PIN, false);

  // Supply of the skin probe divider: off until boardSensorsInit().
  boardGpioOutput(BABY_TEMP_EN, false);

  // Inputs.
  boardGpioInput(ON_OFF_SWITCH, BoardPull::None); // pressed = HIGH
  boardGpioInput(USB_FAULT, BoardPull::Up);       // open drain, active low
  boardGpioInput(FAN_SPEED_FEEDBACK, BoardPull::Up);
}
