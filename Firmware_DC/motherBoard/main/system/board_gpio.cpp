#include "system/board_gpio.h"

#include "driver/gpio.h"
#include "esp_err.h"

namespace {

void output(gpio_num_t pin, bool high, gpio_mode_t mode)
{
  ESP_ERROR_CHECK(gpio_set_level(pin, high ? 1 : 0));
  gpio_config_t cfg = {};
  cfg.pin_bit_mask = 1ULL << pin;
  cfg.mode         = mode;
  cfg.pull_up_en   = GPIO_PULLUP_DISABLE;
  cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
  cfg.intr_type    = GPIO_INTR_DISABLE;
  ESP_ERROR_CHECK(gpio_config(&cfg));
}

} // namespace

void boardGpioOutput(gpio_num_t pin, bool high) { output(pin, high, GPIO_MODE_OUTPUT); }

void boardGpioOutputReadable(gpio_num_t pin, bool high)
{
  output(pin, high, GPIO_MODE_INPUT_OUTPUT);
}

void boardGpioInput(gpio_num_t pin, BoardPull pull)
{
  gpio_config_t cfg = {};
  cfg.pin_bit_mask = 1ULL << pin;
  cfg.mode         = GPIO_MODE_INPUT;
  cfg.pull_up_en   = (pull == BoardPull::Up) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
  cfg.pull_down_en = (pull == BoardPull::Down) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
  cfg.intr_type    = GPIO_INTR_DISABLE;
  ESP_ERROR_CHECK(gpio_config(&cfg));
}
