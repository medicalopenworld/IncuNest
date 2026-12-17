#include "system/power_rails.h"

#include "driver/gpio.h"

#include "config/board.h"
#include "system/board_gpio.h"

void powerRailsInit(void)
{
  // IO39..IO42 are the default JTAG pins of the ESP32-S3: using them as GPIO
  // rules out an external JTAG probe on this board.
  boardGpioInput(MAINS_OK_PIN, BoardPull::None); // external 10k pull-up
}

void pwr5vSet(bool on) { boardGpioOutput(PWR_5V_EN, on); }

void gsmPowerSet(bool on) { boardGpioOutput(GSM_PWR_EN, on); }

bool mainsPresentPin(void) { return gpio_get_level(MAINS_OK_PIN) == 1; }
