#include "drivers/buzzer.h"

#include "driver/ledc.h"
#include "esp_log.h"

#include "config/board.h"

namespace {

const char *TAG = "BUZZER";

// LEDC resources of the buzzer. The current firmware uses channel 1, which in
// the Arduino core falls on timer 0; the actuators of block B take theirs from
// the other timers (each PWM frequency needs its own timer).
constexpr ledc_mode_t kMode       = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer     = LEDC_TIMER_0;
constexpr ledc_channel_t kChannel = LEDC_CHANNEL_1;
constexpr uint32_t kFrequencyHz   = 400; // BUZZER_PWM_FREQUENCY

bool s_ready       = false;
uint32_t s_written = 0;

} // namespace

bool buzzerInit(void)
{
  ledc_timer_config_t timer = {};
  timer.speed_mode          = kMode;
  timer.duty_resolution     = LEDC_TIMER_8_BIT;
  timer.timer_num           = kTimer;
  timer.freq_hz             = kFrequencyHz;
  timer.clk_cfg             = LEDC_AUTO_CLK;
  esp_err_t err             = ledc_timer_config(&timer);
  if (err == ESP_OK) {
    ledc_channel_config_t channel = {};
    channel.gpio_num              = BUZZER;
    channel.speed_mode            = kMode;
    channel.channel               = kChannel;
    channel.timer_sel             = kTimer;
    channel.duty                  = 0;
    channel.hpoint                = 0;
    err                           = ledc_channel_config(&channel);
  }
  s_ready   = (err == ESP_OK);
  s_written = 0;
  if (!s_ready) {
    ESP_LOGE(TAG, "PWM NOT CONFIGURED (%s): NO AUDIBLE ALARM FROM THE MOTHERBOARD",
             esp_err_to_name(err));
  }
  return s_ready;
}

void buzzerSetDuty(uint32_t duty)
{
  if (!s_ready) {
    return;
  }
  if (duty > kBuzzerPeakDuty) {
    duty = kBuzzerPeakDuty;
  }
  if (duty == s_written) {
    return;
  }
  if (ledc_set_duty(kMode, kChannel, duty) == ESP_OK && ledc_update_duty(kMode, kChannel) == ESP_OK) {
    s_written = duty;
  }
}

bool buzzerReady(void)
{
  return s_ready;
}
