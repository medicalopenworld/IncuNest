/*
 * Plain GPIO set-up for the motherBoard, on top of the ESP-IDF GPIO driver.
 *
 * Both functions go through gpio_config(), which also selects the GPIO
 * function of the pad. That matters on this board: IO39..IO42 start up as JTAG
 * pins, and setting only their direction would leave them as JTAG.
 */
#pragma once

#include "soc/gpio_num.h"

enum class BoardPull { None, Up, Down };

// Makes the pin a push-pull output. The level is written before the output is
// enabled, so the pin never shows the opposite level on its way from input.
void boardGpioOutput(gpio_num_t pin, bool high);

// The same, with the input of the pad left on: gpio_get_level() then gives
// the real level of the pin, not 0. For the outputs whose level is checked
// before acting (the actuators).
void boardGpioOutputReadable(gpio_num_t pin, bool high);

// Makes the pin an input with the given internal pull resistor.
void boardGpioInput(gpio_num_t pin, BoardPull pull);
