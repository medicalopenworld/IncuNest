#include "drivers/fan_pwm.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"

#include "config/board.h"

namespace {

const char *TAG = "FANPWM";

constexpr ledc_mode_t kMode             = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer           = LEDC_TIMER_3;
constexpr ledc_channel_t kCtlChannel    = LEDC_CHANNEL_6; // FAN_CTL_PWM_CHANNEL
constexpr ledc_channel_t kSupplyChannel = LEDC_CHANNEL_7; // FAN_PWM_CHANNEL
constexpr uint32_t kFrequencyHz         = 400;            // FAN_PWM_FREQUENCY
constexpr uint32_t kMaxDuty             = 255;

bool s_ready          = false;
uint32_t s_supply     = 0;
uint32_t s_ctl        = 0;

esp_err_t channel(gpio_num_t pin, ledc_channel_t ch)
{
  ledc_channel_config_t cfg = {};
  cfg.gpio_num              = pin;
  cfg.speed_mode            = kMode;
  cfg.channel               = ch;
  cfg.timer_sel             = kTimer;
  cfg.duty                  = 0;
  cfg.hpoint                = 0;
  return ledc_channel_config(&cfg);
}

bool openDrain(gpio_num_t pin)
{
  gpio_io_config_t io = {};
  return gpio_get_io_config(pin, &io) == ESP_OK && io.od;
}

void write(ledc_channel_t ch, uint32_t duty, uint32_t *written)
{
  if (duty > kMaxDuty) {
    duty = kMaxDuty;
  }
  if (duty == *written) {
    return;
  }
  const uint32_t raw = (duty == kMaxDuty) ? (kMaxDuty + 1) : duty;
  if (ledc_set_duty(kMode, ch, raw) == ESP_OK && ledc_update_duty(kMode, ch) == ESP_OK) {
    *written = duty;
  }
}

} // namespace

bool fanPwmInit(void)
{
  s_ready  = false;
  s_supply = 0;
  s_ctl    = 0;

  // FAN_CTL first as a plain open-drain output held low: from here on the pin
  // can never drive the line high, whatever happens below. (Until now it was
  // an input; the fan has no supply while the common enable is low.)
  esp_err_t err = gpio_set_level(FAN_CTL, 0);
  if (err == ESP_OK) {
    gpio_config_t od = {};
    od.pin_bit_mask  = 1ULL << FAN_CTL;
    od.mode          = GPIO_MODE_OUTPUT_OD;
    od.pull_up_en    = GPIO_PULLUP_DISABLE;
    od.pull_down_en  = GPIO_PULLDOWN_DISABLE;
    od.intr_type     = GPIO_INTR_DISABLE;
    err              = gpio_config(&od);
  }
  if (err == ESP_OK) {
    ledc_timer_config_t timer = {};
    timer.speed_mode          = kMode;
    timer.duty_resolution     = LEDC_TIMER_8_BIT;
    timer.timer_num           = kTimer;
    timer.freq_hz             = kFrequencyHz;
    timer.clk_cfg             = LEDC_AUTO_CLK;
    err                       = ledc_timer_config(&timer);
  }
  if (err == ESP_OK) {
    err = channel(FAN_CTL, kCtlChannel);
  }
  if (err == ESP_OK) {
    // Routing the PWM to the pin must not have taken the open drain away
    // (in the current firmware gpio_set_direction() did, and the fan gave
    // 0 rpm: docs/hw19.md). Set again, and checked.
    err = gpio_od_enable(FAN_CTL);
  }
  if (err == ESP_OK) {
    err = channel(FAN, kSupplyChannel);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "PWM NOT CONFIGURED (%s): THE FAN CANNOT RUN", esp_err_to_name(err));
    return false;
  }
  if (!openDrain(FAN_CTL)) {
    ESP_LOGE(TAG, "FAN_CTL IS NOT IN OPEN DRAIN: THE FAN CANNOT RUN");
    return false;
  }
  s_ready = true;
  return true;
}

bool fanPwmReady(void)
{
  return s_ready;
}

void fanPwmWrite(uint32_t supply_duty, uint32_t ctl_duty)
{
  if (!s_ready) {
    return;
  }
  write(kSupplyChannel, supply_duty, &s_supply);
  write(kCtlChannel, ctl_duty, &s_ctl);
}