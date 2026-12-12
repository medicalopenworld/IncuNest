#include "modules/actuators/actuators_module.h"

#include <cstdarg>
#include <cstdio>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "actuator_bench.h"
#include "config/board.h"
#include "drivers/fan_pwm.h"
#include "fan_speed.h"
#include "modules/alarms/alarms_module.h"
#include "modules/sensors/fan_tach_input.h"
#include "modules/sensors/sensors_module.h"

namespace {

const char *TAG = "ACT";

constexpr TickType_t kPeriod      = pdMS_TO_TICKS(10);
constexpr uint32_t kStackBytes    = 4096;
constexpr UBaseType_t kPriority   = 6; // with the alarms, above the link (5) and the sensors (4)
constexpr UBaseType_t kBenchQueue = 4;

QueueHandle_t s_bench_orders = nullptr;
FanSetup s_stored            = {}; // read once at start-up

// Owned by the control task.
FanControl s_fan;
FanSpeed s_speed;
ActuatorBench s_bench;

portMUX_TYPE s_mux       = portMUX_INITIALIZER_UNLOCKED; // guards what follows
ActuatorsStatus s_status = {};
struct Diag {
  uint32_t cycles;
  uint32_t cycle_us_last;
  uint32_t cycle_us_max;
  uint32_t interlocks;
} s_diag = {};

uint32_t nowMs(void)
{
  const uint32_t now = esp_log_timestamp();
  return (now != 0) ? now : 1; // 0 means "never" to the fan speed
}

// The heater and the lamp hang from the same enable as the fan and nothing
// drives them yet (B2, B4): their pins must read low for the enable to go up.
// They are read back from the pad, not from what was last written.
bool othersAtRest(void)
{
  return gpio_get_level(HEATER) == 0 && gpio_get_level(PHOTOTHERAPY) == 0;
}

// gpio_get_level() of a pad whose input is off gives 0 whatever the pin does,
// and the check above would pass without checking anything.
bool readable(gpio_num_t pin)
{
  gpio_io_config_t io = {};
  return gpio_get_io_config(pin, &io) == ESP_OK && io.ie;
}

bool s_readback = false; // set once at start-up

void applyOutputs(const FanOutputs &fan, bool enable, bool was_enabled)
{
  if (enable && !was_enabled) {
    // Switching on: the fan finds its speed input already set when it gets
    // its supply.
    fanPwmWrite(fan.supply_duty, fan.ctl_duty);
    gpio_set_level(ACTUATORS_EN, 1);
    return;
  }
  gpio_set_level(ACTUATORS_EN, enable ? 1 : 0);
  if (enable) {
    fanPwmWrite(fan.supply_duty, fan.ctl_duty);
  } else {
    fanPwmWrite(0, 0);
  }
}

void controlTask(void *)
{
  if (esp_task_wdt_add(nullptr) != ESP_OK) {
    ESP_LOGE(TAG, "control task not watched by the watchdog");
  }
  bool enabled        = false;
  bool was_interlock  = false;
  bool was_commanded  = false;
  bool was_closed     = false;
  bool was_cut        = false;
  bool was_bench      = false;
  TickType_t wake     = xTaskGetTickCount();
  for (;;) {
    const int64_t t0   = esp_timer_get_time();
    const uint32_t now = nowMs();

    ActuatorBenchOrder order;
    while (xQueueReceive(s_bench_orders, &order, 0) == pdTRUE) {
      s_bench.apply(order, now);
      ESP_LOGW(TAG, "bench: order taken (fan %s), %u s",
               s_bench.fanOn() ? "ON" : "follows the unit",
               static_cast<unsigned>(s_bench.leftMs(now) / 1000u));
    }
    const bool bench = s_bench.update(now);
    if (was_bench && !bench) {
      ESP_LOGW(TAG, "bench: orders over, the actuators follow the unit again");
    }
    was_bench = bench;

    // Tachometer: every period that arrived, then the timeout.
    for (uint32_t period = fanTachNextPeriod(); period != 0; period = fanTachNextPeriod()) {
      s_speed.period(period, now);
    }
    s_speed.tick(now);

    const AlarmsStatus alarms = alarmsStatus();
    const FanSetup setup      = s_bench.setup(s_stored);
    FanInputs in              = {};
    in.commanded              = s_bench.fanOn(); // the unit's own order: next step of B1
    in.must_cut               = alarms.running && alarms.fan_must_cut;
    in.rpm                    = s_speed.rpm();
    const FanOutputs fan      = s_fan.update(setup, in, now);

    // The common enable: up while the fan is ordered (as turnFans() of the
    // current firmware, which does not look at the alarms), and only with the
    // other two loads at rest.
    const bool interlock = fan.commanded && !othersAtRest();
    const bool enable    = fan.commanded && !interlock && fanPwmReady() && s_readback;
    applyOutputs(fan, enable, enabled);
    enabled = enable;

    if (interlock && !was_interlock) {
      ESP_LOGE(TAG, "ACTUATORS NOT ENABLED: heater pin %d, lamp pin %d (both must read 0)",
               gpio_get_level(HEATER), gpio_get_level(PHOTOTHERAPY));
    }
    if (fan.commanded != was_commanded) {
      ESP_LOGI(TAG, "fan %s (duty %u, %s)", fan.commanded ? "ON" : "off",
               static_cast<unsigned>(fan.ctl_duty),
               (setup.has_feedback && setup.pid_enabled) ? "speed loop after the spin-up"
                                                         : "fixed duty");
    }
    if (fan.loop_closed != was_closed) {
      ESP_LOGI(TAG, "fan speed loop %s at %.0f rpm", fan.loop_closed ? "closed" : "open", in.rpm);
    }
    if (in.must_cut != was_cut) {
      ESP_LOGW(TAG, "the alarms %s the fan", in.must_cut ? "CUT" : "no longer cut");
    }
    was_commanded = fan.commanded;
    was_closed    = fan.loop_closed;
    was_cut       = in.must_cut;

    const uint32_t cycle_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    portENTER_CRITICAL(&s_mux);
    s_status.running       = true;
    s_status.pwm_ready     = fanPwmReady();
    s_status.enable        = enable;
    s_status.interlock     = interlock;
    s_status.fan_setup     = setup;
    s_status.fan           = fan;
    s_status.fan_rpm       = static_cast<float>(in.rpm);
    s_status.fan_glitches  = fanTachGlitches();
    s_status.bench         = bench;
    s_status.bench_left_ms = s_bench.leftMs(now);
    s_diag.cycles++;
    s_diag.cycle_us_last = cycle_us;
    if (cycle_us > s_diag.cycle_us_max) {
      s_diag.cycle_us_max = cycle_us;
    }
    if (interlock && !was_interlock) {
      s_diag.interlocks++;
    }
    portEXIT_CRITICAL(&s_mux);
    was_interlock = interlock;

    esp_task_wdt_reset();
    vTaskDelayUntil(&wake, kPeriod);
  }
}

struct Writer {
  char *buf;
  size_t len;
  size_t used;

  void add(const char *fmt, ...) __attribute__((format(printf, 2, 3)))
  {
    if (used >= len) {
      return;
    }
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf + used, len - used, fmt, args);
    va_end(args);
    if (n > 0) {
      used += static_cast<size_t>(n);
    }
  }
};

const char *yesNo(bool value)
{
  return value ? "true" : "false";
}

} // namespace

void actuatorsStart(const DeviceSettings &settings)
{
  if (s_bench_orders != nullptr) {
    return;
  }
  s_stored.has_feedback = (settings.fanHasSpeedFeedback != 0);
  s_stored.pid_enabled  = (settings.fanPidEnabled != 0);
  // Already checked when read from storage (settings.h); a duty out of range
  // here would be a programming error, and falls to the default.
  s_stored.ctl_pwm = (settings.fanCtlPwm >= 1 && settings.fanCtlPwm <= 255)
                         ? static_cast<uint32_t>(settings.fanCtlPwm)
                         : static_cast<uint32_t>(settings_defaults::kFanCtlPwm);
  s_stored.supply_pwm = (settings.fanPwrSupplyPwm >= 1 && settings.fanPwrSupplyPwm <= 255)
                            ? static_cast<uint32_t>(settings.fanPwrSupplyPwm)
                            : static_cast<uint32_t>(settings_defaults::kFanPwrSupplyPwm);
  s_status.fan_setup = s_stored;

  s_readback = readable(HEATER) && readable(PHOTOTHERAPY);
  if (!s_readback) {
    ESP_LOGE(TAG, "HEATER AND LAMP PINS CANNOT BE READ BACK: THE ACTUATORS WILL NOT BE ENABLED");
  }
  const bool pwm  = fanPwmInit();
  const bool tach = fanTachStart();
  if (!tach) {
    ESP_LOGE(TAG, "fan tachometer not available");
  }
  s_bench_orders = xQueueCreate(kBenchQueue, sizeof(ActuatorBenchOrder));
  if (s_bench_orders == nullptr ||
      xTaskCreate(controlTask, "control", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "CONTROL TASK NOT STARTED: NO ACTUATOR WILL RUN");
    return;
  }
  ESP_LOGI(TAG, "actuators off; fan: tachometer %s, speed loop %s, duty %u, supply %u, PWM %s",
           s_stored.has_feedback ? "yes" : "no", s_stored.pid_enabled ? "enabled" : "disabled",
           static_cast<unsigned>(s_stored.ctl_pwm), static_cast<unsigned>(s_stored.supply_pwm),
           pwm ? "ready" : "FAILED");
}

ActuatorsStatus actuatorsStatus(void)
{
  portENTER_CRITICAL(&s_mux);
  const ActuatorsStatus copy = s_status;
  portEXIT_CRITICAL(&s_mux);
  return copy;
}

bool actuatorsBenchCommand(const char *text)
{
  ActuatorBenchOrder order;
  if (s_bench_orders == nullptr || !actuatorBenchParse(text, &order)) {
    return false;
  }
  return xQueueSend(s_bench_orders, &order, 0) == pdTRUE;
}

size_t actuatorsJson(char *buf, size_t len)
{
  portENTER_CRITICAL(&s_mux);
  const ActuatorsStatus st = s_status;
  const Diag diag          = s_diag;
  portEXIT_CRITICAL(&s_mux);
  const SensorsSnapshot sensors = sensorsSnapshot();

  Writer out = {buf, len, 0};
  out.add("{\"running\":%s,\"enable\":%s,\"interlock\":%s,\"readback\":%s,\"heater_pin\":%d,"
          "\"lamp_pin\":%d,\"bench\":%s,\"bench_left_s\":%u",
          yesNo(st.running), yesNo(st.enable), yesNo(st.interlock), yesNo(s_readback),
          gpio_get_level(HEATER),
          gpio_get_level(PHOTOTHERAPY), yesNo(st.bench),
          static_cast<unsigned>((st.bench_left_ms + 999u) / 1000u));
  out.add(",\"fan\":{\"pwm\":\"%s\",\"commanded\":%s,\"energised\":%s,\"rpm\":%.0f,\"ctl\":%u,"
          "\"supply\":%u,\"loop\":%s,\"pid_out\":%.2f,\"tach\":%s,\"pid_en\":%s,\"ctl_pwm\":%u,"
          "\"supply_pwm\":%u,\"glitches\":%u",
          st.pwm_ready ? "ok" : "FAILED", yesNo(st.fan.commanded), yesNo(st.fan.energised),
          static_cast<double>(st.fan_rpm), static_cast<unsigned>(st.fan.ctl_duty),
          static_cast<unsigned>(st.fan.supply_duty), yesNo(st.fan.loop_closed), st.fan.pid_output,
          yesNo(st.fan_setup.has_feedback), yesNo(st.fan_setup.pid_enabled),
          static_cast<unsigned>(st.fan_setup.ctl_pwm), static_cast<unsigned>(st.fan_setup.supply_pwm),
          static_cast<unsigned>(st.fan_glitches));
  if (sensorReadingFresh(sensors.fan_ok_ms)) {
    out.add(",\"v\":%.3f,\"a\":%.3f}", static_cast<double>(sensors.fan_v),
            static_cast<double>(sensors.fan_a));
  } else {
    out.add(",\"v\":null,\"a\":null}");
  }
  out.add(",\"cycles\":%u,\"cycle_us\":%u,\"cycle_us_max\":%u,\"interlocks\":%u}",
          static_cast<unsigned>(diag.cycles), static_cast<unsigned>(diag.cycle_us_last),
          static_cast<unsigned>(diag.cycle_us_max), static_cast<unsigned>(diag.interlocks));
  return (out.used < len) ? out.used : 0;
}
