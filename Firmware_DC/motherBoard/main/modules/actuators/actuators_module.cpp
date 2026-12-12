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
#include "fan_selftest.h"
#include "fan_speed.h"
#include "modules/alarms/alarms_module.h"
#include "modules/sensors/fan_tach_input.h"
#include "modules/sensors/sensors_module.h"
#include "protocol/CommTask.h"
#include "settings_keys.h"
#include "system/nvs_kv_store.h"

namespace {

const char *TAG = "ACT";

constexpr TickType_t kPeriod      = pdMS_TO_TICKS(10);
constexpr uint32_t kStackBytes    = 4096;
constexpr UBaseType_t kPriority   = 6; // with the alarms, above the link (5) and the sensors (4)
constexpr UBaseType_t kBenchQueue = 4;
// The control task neither writes to the log nor to storage: both can hold a
// task for milliseconds. A helper task of low priority does it.
constexpr uint32_t kAuxStackBytes  = 4096;
constexpr UBaseType_t kAuxPriority = 2;
constexpr UBaseType_t kLogQueueLen = 12;
constexpr TickType_t kAuxWait      = pdMS_TO_TICKS(20);

struct LogLine {
  esp_log_level_t level;
  char text[108];
};

QueueHandle_t s_bench_orders = nullptr;
QueueHandle_t s_log          = nullptr; // messages of the control task waiting to be written
QueueHandle_t s_store        = nullptr; // "has tachometer" (uint8_t) waiting to be stored
FanSetup s_stored            = {};      // read at start-up; the start-up test updates has_feedback
bool s_cold_start            = false;
bool s_readback              = false;   // set once at start-up

// Owned by the control task.
FanControl s_fan;
FanSpeed s_speed;
ActuatorBench s_bench;
FanSelfTest s_test;

portMUX_TYPE s_mux       = portMUX_INITIALIZER_UNLOCKED; // guards what follows
ActuatorsStatus s_status = {};
struct Diag {
  uint32_t cycles;
  uint32_t cycle_us_last;
  uint32_t cycle_us_max;
  uint32_t interlocks;
  uint32_t logs_dropped;
  uint32_t tests;
} s_diag = {};

void say(esp_log_level_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void say(esp_log_level_t level, const char *fmt, ...)
{
  LogLine line;
  line.level = level;
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(line.text, sizeof(line.text), fmt, args);
  va_end(args);
  if (xQueueSend(s_log, &line, 0) != pdTRUE) {
    portENTER_CRITICAL(&s_mux);
    s_diag.logs_dropped++;
    portEXIT_CRITICAL(&s_mux);
  }
}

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

void applyOutputs(uint32_t supply_duty, uint32_t ctl_duty, bool enable, bool was_enabled)
{
  if (enable && !was_enabled) {
    // Switching on: the fan finds its speed input already set when it gets
    // its supply.
    fanPwmWrite(supply_duty, ctl_duty);
    gpio_set_level(ACTUATORS_EN, 1);
    return;
  }
  gpio_set_level(ACTUATORS_EN, enable ? 1 : 0);
  if (enable) {
    fanPwmWrite(supply_duty, ctl_duty);
  } else {
    fanPwmWrite(0, 0);
  }
}

// What the display has ordered in this session: a control or the phototherapy
// on (turnFans(in3.phototherapy || in3.actuation) of the current firmware).
// What was stored before a reset does not count until the display repeats it,
// which it does once a second: resuming by itself comes with its own step.
bool unitOrdersFan(const HmiLinkStatus &hmi)
{
  return hmi.has_cmd && (hmi.actuation != 0 || hmi.phototherapy_requested);
}

void reportTest(const FanTestReport &r)
{
  if (r.no_monitor) {
    say(ESP_LOG_ERROR, "fan test: NO CURRENT READING, the fan cannot be vouched for");
  } else if (r.current_low) {
    say(ESP_LOG_ERROR, "fan test: FAIL, current %.3f A below %.2f A (no fan, or open wiring)",
        static_cast<double>(r.amps), static_cast<double>(kFanTestMinA));
  } else if (r.current_high) {
    say(ESP_LOG_ERROR, "fan test: FAIL, current %.3f A above %.2f A",
        static_cast<double>(r.amps), static_cast<double>(kFanTestMaxA));
  } else {
    say(ESP_LOG_INFO, "fan test: current %.3f A (offset %.3f A), %s (%.0f rpm)",
        static_cast<double>(r.amps), static_cast<double>(r.offset_a),
        r.has_feedback ? "tachometer" : "NO tachometer", r.rpm);
  }
  if (r.rpm_low) {
    say(ESP_LOG_ERROR, "fan test: FAIL, %.0f rpm below %.0f", r.rpm, kFanTestMinRpm);
  }
  if (r.loop_checked) {
    say(r.outlet_blocked ? ESP_LOG_ERROR : ESP_LOG_INFO, "fan test: duty %.1f to hold %.0f rpm%s",
        r.loop_duty, kFanTargetRpm, r.outlet_blocked ? ": AIR OUTLET BLOCKED?" : "");
  }
}

void controlTask(void *)
{
  if (esp_task_wdt_add(nullptr) != ESP_OK) {
    ESP_LOGE(TAG, "control task not watched by the watchdog");
  }
  bool enabled          = false;
  bool was_interlock    = false;
  bool was_commanded    = false;
  bool was_closed       = false;
  bool was_cut          = false;
  bool was_bench        = false;
  bool was_unit         = false;
  bool was_testing      = false;
  bool test_wanted      = s_cold_start; // the start-up test, on a cold start
  bool cold_test        = s_cold_start; // that one is not refused: nothing has run yet
  uint32_t declare_mask = 0;            // what the test found, still to be told to the alarms
  TickType_t wake       = xTaskGetTickCount();
  for (;;) {
    const int64_t t0   = esp_timer_get_time();
    const uint32_t now = nowMs();

    ActuatorBenchOrder order;
    while (xQueueReceive(s_bench_orders, &order, 0) == pdTRUE) {
      s_bench.apply(order, now);
      if (order.selftest) {
        test_wanted = true;
      }
      say(ESP_LOG_WARN, "bench: order taken (fan %s%s), %u s",
          s_bench.fanOn() ? "ON" : "follows the unit", order.selftest ? ", start-up test" : "",
          static_cast<unsigned>(s_bench.leftMs(now) / 1000u));
    }
    const bool bench = s_bench.update(now);
    if (was_bench && !bench) {
      say(ESP_LOG_WARN, "bench: orders over, the actuators follow the unit again");
    }
    was_bench = bench;

    // Tachometer: every period that arrived, then the timeout.
    for (uint32_t period = fanTachNextPeriod(); period != 0; period = fanTachNextPeriod()) {
      s_speed.period(period, now);
    }
    s_speed.tick(now);
    const double rpm = s_speed.rpm();

    const bool unit       = unitOrdersFan(CommunicationHost_Status());
    const bool fan_wanted = s_bench.fanOn() || unit;
    if (unit != was_unit) {
      say(ESP_LOG_INFO, "the display %s the fan", unit ? "orders" : "no longer orders");
    }
    was_unit = unit;

    // The start-up test of the fan: on a cold start, or when the bench asks.
    // Never over a fan that is running.
    if (test_wanted && !s_test.running()) {
      test_wanted = false;
      if (!cold_test && (was_commanded || fan_wanted)) {
        say(ESP_LOG_WARN, "fan test refused: the fan is ordered on");
      } else {
        cold_test = false;
        s_test.start(s_stored, now);
        say(ESP_LOG_INFO, "fan test started");
        portENTER_CRITICAL(&s_mux);
        s_diag.tests++;
        portEXIT_CRITICAL(&s_mux);
      }
    }
    FanTestDrive drive = {};
    if (s_test.running()) {
      const SensorsSnapshot sensors = sensorsSnapshot();
      FanTestInputs tin             = {};
      tin.amps_seq                  = sensors.fan_samples;
      tin.amps                      = sensors.fan_a;
      tin.rpm                       = rpm;
      drive                         = s_test.update(tin, now);
    }
    const bool testing = s_test.running();
    if (was_testing && !testing) {
      const FanTestReport &r = s_test.report();
      reportTest(r);
      if (r.feedback_decided && r.has_feedback != s_stored.has_feedback) {
        s_stored.has_feedback = r.has_feedback;
        const uint8_t value   = r.has_feedback ? 1 : 0;
        if (xQueueSend(s_store, &value, 0) != pdTRUE) {
          say(ESP_LOG_ERROR, "fan test: the tachometer result could NOT be queued for storage");
        }
      }
      if (r.fanFailure()) {
        declare_mask |= 1u << ALARM_FAN_FAILURE;
      }
      if (r.outlet_blocked) {
        declare_mask |= 1u << ALARM_AIR_OUTLET_BLOCKED;
      }
    }
    was_testing = testing;
    // The alarm task may not be up yet on a cold start: asked again until taken.
    for (int id = ALARM_NONE + 1; declare_mask != 0 && id < ALARM_COUNT; ++id) {
      if ((declare_mask & (1u << id)) && alarmsDeclare(static_cast<AlarmId>(id))) {
        declare_mask &= ~(1u << id);
      }
    }

    const AlarmsStatus alarms = alarmsStatus();
    const FanSetup setup      = s_bench.setup(s_stored);
    FanInputs in              = {};
    in.commanded              = fan_wanted && !testing; // the test has the fan to itself
    in.must_cut               = alarms.running && alarms.fan_must_cut;
    in.rpm                    = rpm;
    const FanOutputs fan      = s_fan.update(setup, in, now);

    // The common enable: up while the fan is ordered (as turnFans() of the
    // current firmware, which does not look at the alarms) or under test, and
    // only with the other two loads at rest.
    const bool wanted    = fan.commanded || testing;
    const bool interlock = wanted && !othersAtRest();
    const bool enable    = wanted && !interlock && fanPwmReady() && s_readback;
    const uint32_t supply_written = !enable ? 0 : testing ? drive.supply_duty : fan.supply_duty;
    const uint32_t ctl_written    = !enable ? 0 : testing ? drive.ctl_duty : fan.ctl_duty;
    applyOutputs(supply_written, ctl_written, enable, enabled);
    enabled = enable;

    if (interlock && !was_interlock) {
      say(ESP_LOG_ERROR, "ACTUATORS NOT ENABLED: heater pin %d, lamp pin %d (both must read 0)",
          gpio_get_level(HEATER), gpio_get_level(PHOTOTHERAPY));
    }
    if (fan.commanded != was_commanded) {
      say(ESP_LOG_INFO, "fan %s (duty %u, %s)", fan.commanded ? "ON" : "off",
          static_cast<unsigned>(fan.ctl_duty),
          (setup.has_feedback && setup.pid_enabled) ? "speed loop after the spin-up"
                                                    : "fixed duty");
    }
    if (fan.loop_closed != was_closed) {
      say(ESP_LOG_INFO, "fan speed loop %s at %.0f rpm", fan.loop_closed ? "closed" : "open", rpm);
    }
    if (in.must_cut != was_cut) {
      say(ESP_LOG_WARN, "the alarms %s the fan", in.must_cut ? "CUT" : "no longer cut");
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
    s_status.supply_written = supply_written;
    s_status.ctl_written    = ctl_written;
    s_status.fan_rpm       = static_cast<float>(rpm);
    s_status.fan_glitches  = fanTachGlitches();
    s_status.unit_orders_fan = unit;
    s_status.bench         = bench;
    s_status.bench_left_ms = s_bench.leftMs(now);
    s_status.test_phase    = s_test.phase();
    s_status.test          = s_test.report();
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

// Writes what the control task has to say, and stores what its start-up test
// decided.
void auxTask(void *)
{
  NvsKvStore kv;
  for (;;) {
    LogLine line;
    if (xQueueReceive(s_log, &line, kAuxWait) == pdTRUE) {
      ESP_LOG_LEVEL(line.level, TAG, "%s", line.text);
    }
    uint8_t has_feedback = 0;
    if (xQueueReceive(s_store, &has_feedback, 0) == pdTRUE) {
      if (kv.setU8(settings_keys::NS_CFG, settings_keys::KEY_FAN_RPM_FEEDBACK, has_feedback) == KvStatus::Ok) {
        ESP_LOGW(TAG, "stored: this unit has %s", has_feedback ? "a fan tachometer"
                                                              : "NO fan tachometer");
      } else {
        ESP_LOGE(TAG, "THE TACHOMETER RESULT COULD NOT BE STORED");
      }
    }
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

void actuatorsStart(const DeviceSettings &settings, bool restore_state)
{
  if (s_bench_orders != nullptr) {
    return;
  }
  s_cold_start          = !restore_state;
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
  s_log          = xQueueCreate(kLogQueueLen, sizeof(LogLine));
  s_store        = xQueueCreate(1, sizeof(uint8_t));
  if (s_bench_orders == nullptr || s_log == nullptr || s_store == nullptr ||
      xTaskCreate(auxTask, "act_aux", kAuxStackBytes, nullptr, kAuxPriority, nullptr) != pdPASS ||
      xTaskCreate(controlTask, "control", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "CONTROL TASK NOT STARTED: NO ACTUATOR WILL RUN");
    return;
  }
  ESP_LOGI(TAG, "actuators off; fan: tachometer %s, speed loop %s, duty %u, supply %u, PWM %s; %s",
           s_stored.has_feedback ? "yes" : "no", s_stored.pid_enabled ? "enabled" : "disabled",
           static_cast<unsigned>(s_stored.ctl_pwm), static_cast<unsigned>(s_stored.supply_pwm),
           pwm ? "ready" : "FAILED",
           s_cold_start ? "cold start: fan test follows" : "resumed: no fan test");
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
          "\"lamp_pin\":%d,\"unit\":%s,\"bench\":%s,\"bench_left_s\":%u",
          yesNo(st.running), yesNo(st.enable), yesNo(st.interlock), yesNo(s_readback),
          gpio_get_level(HEATER), gpio_get_level(PHOTOTHERAPY), yesNo(st.unit_orders_fan),
          yesNo(st.bench), static_cast<unsigned>((st.bench_left_ms + 999u) / 1000u));
  out.add(",\"fan\":{\"pwm\":\"%s\",\"commanded\":%s,\"energised\":%s,\"rpm\":%.0f,\"ctl\":%u,"
          "\"supply\":%u,\"loop\":%s,\"pid_out\":%.2f,\"tach\":%s,\"pid_en\":%s,\"ctl_pwm\":%u,"
          "\"supply_pwm\":%u,\"glitches\":%u",
          st.pwm_ready ? "ok" : "FAILED", yesNo(st.fan.commanded), yesNo(st.fan.energised),
          static_cast<double>(st.fan_rpm), static_cast<unsigned>(st.ctl_written),
          static_cast<unsigned>(st.supply_written), yesNo(st.fan.loop_closed), st.fan.pid_output,
          yesNo(st.fan_setup.has_feedback), yesNo(st.fan_setup.pid_enabled),
          static_cast<unsigned>(st.fan_setup.ctl_pwm), static_cast<unsigned>(st.fan_setup.supply_pwm),
          static_cast<unsigned>(st.fan_glitches));
  if (sensorReadingFresh(sensors.fan_ok_ms)) {
    out.add(",\"v\":%.3f,\"a\":%.3f}", static_cast<double>(sensors.fan_v),
            static_cast<double>(sensors.fan_a));
  } else {
    out.add(",\"v\":null,\"a\":null}");
  }
  const FanTestReport &t = st.test;
  out.add(",\"fan_test\":{\"runs\":%u,\"phase\":%u,\"done\":%s,\"failure\":%s,\"no_monitor\":%s,"
          "\"low\":%s,\"high\":%s,\"offset\":%.3f,\"a\":%.3f,\"tach_decided\":%s,\"tach\":%s,"
          "\"rpm\":%.0f,\"rpm_low\":%s,\"loop_checked\":%s,\"loop_duty\":%.1f,\"blocked\":%s}",
          static_cast<unsigned>(diag.tests), static_cast<unsigned>(st.test_phase), yesNo(t.done),
          yesNo(t.fanFailure()), yesNo(t.no_monitor), yesNo(t.current_low), yesNo(t.current_high),
          static_cast<double>(t.offset_a), static_cast<double>(t.amps), yesNo(t.feedback_decided),
          yesNo(t.has_feedback), t.rpm, yesNo(t.rpm_low), yesNo(t.loop_checked), t.loop_duty,
          yesNo(t.outlet_blocked));
  out.add(",\"cycles\":%u,\"cycle_us\":%u,\"cycle_us_max\":%u,\"interlocks\":%u,"
          "\"logs_dropped\":%u}",
          static_cast<unsigned>(diag.cycles), static_cast<unsigned>(diag.cycle_us_last),
          static_cast<unsigned>(diag.cycle_us_max), static_cast<unsigned>(diag.interlocks),
          static_cast<unsigned>(diag.logs_dropped));
  return (out.used < len) ? out.used : 0;
}
