#include "drivers/lamp_pwm.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "config/board.h"

namespace {

const char *TAG = "LAMPPWM";

constexpr ledc_mode_t kMode       = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer     = LEDC_TIMER_2;
constexpr ledc_channel_t kChannel = LEDC_CHANNEL_4; // PHOTOTHERAPY_PWM_CHANNEL
constexpr uint32_t kFrequencyHz   = 10000;          // PHOTOTHERAPY_PWM_FREQUENCY
constexpr uint32_t kMaxDuty       = 255;
// A new duty is taken at the end of the PWM period in course: two periods.
constexpr uint32_t kSettleUs      = 2u * 1000000u / kFrequencyHz + 1000u;

bool s_ready    = false;
uint32_t s_duty = 0;

bool readable(void)
{
  gpio_io_config_t io = {};
  return gpio_get_io_config(PHOTOTHERAPY, &io) == ESP_OK && io.ie;
}

} // namespace

bool lampPwmInit(void)
{
  s_ready = false;
  s_duty  = 0;

  ledc_timer_config_t timer = {};
  timer.speed_mode          = kMode;
  timer.duty_resolution     = LEDC_TIMER_8_BIT;
  timer.timer_num           = kTimer;
  timer.freq_hz             = kFrequencyHz;
  timer.clk_cfg             = LEDC_AUTO_CLK;
  esp_err_t err             = ledc_timer_config(&timer);
  if (err == ESP_OK) {
    ledc_channel_config_t cfg = {};
    cfg.gpio_num              = PHOTOTHERAPY;
    cfg.speed_mode            = kMode;
    cfg.channel               = kChannel;
    cfg.timer_sel             = kTimer;
    cfg.duty                  = 0;
    cfg.hpoint                = 0;
    err                       = ledc_channel_config(&cfg);
  }
  if (err == ESP_OK) {
    // Routing the PWM to the pin may have switched the input of the pad off.
    // Only the input is touched here: setting the direction again would take
    // the PWM signal away from the pin.
    err = gpio_input_enable(PHOTOTHERAPY);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "PWM NOT CONFIGURED (%s): THE LAMP CANNOT RUN", esp_err_to_name(err));
    return false;
  }
  if (!readable()) {
    ESP_LOGE(TAG, "THE LAMP PIN CANNOT BE READ BACK: THE LAMP CANNOT RUN");
    return false;
  }
  // A software reset (esp_restart, a panic, the task watchdog) does not reset
  // the PWM peripheral: a lamp that was on keeps its duty until this point,
  // and the duty 0 just configured is only taken at the end of the PWM period
  // in course.
  esp_rom_delay_us(kSettleUs);
  if (gpio_get_level(PHOTOTHERAPY) != 0) {
    ESP_LOGE(TAG, "THE LAMP PIN READS HIGH AT DUTY 0: THE LAMP CANNOT RUN");
    return false;
  }
  s_ready = true;
  return true;
}

bool lampPwmReady(void)
{
  return s_ready;
}

void lampPwmForceOff(void)
{
  // Idle level 0, at once: it does not wait for the end of the PWM period.
  ledc_stop(kMode, kChannel, 0);
  s_ready = false;
  s_duty  = 0;
}

void lampPwmWrite(uint32_t duty)
{
  if (!s_ready) {
    return;
  }
  if (duty > kMaxDuty) {
    duty = kMaxDuty;
  }
  if (duty == s_duty) {
    return;
  }
  const uint32_t raw = (duty == kMaxDuty) ? (kMaxDuty + 1) : duty;
  if (ledc_set_duty(kMode, kChannel, raw) == ESP_OK && ledc_update_duty(kMode, kChannel) == ESP_OK) {
    s_duty = duty;
  }
}

int lampPwmPinLevel(void)
{
  return gpio_get_level(PHOTOTHERAPY);
}