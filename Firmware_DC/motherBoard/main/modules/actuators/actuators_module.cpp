#include "modules/actuators/actuators_module.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "actuator_bench.h"
#include "alarm_detectors.h"
#include "config/board.h"
#include "drivers/fan_pwm.h"
#include "drivers/heater_pwm.h"
#include "drivers/lamp_pwm.h"
#include "fan_selftest.h"
#include "fan_speed.h"
#include "common_enable.h"
#include "heater_control.h"
#include "heater_selftest.h"
#include "heater_cold_test.h"
#include "heater_lock.h"
#include "heater_stuck.h"
#include "humidifier_control.h"
#include "modules/alarms/alarms_module.h"
#include "modules/control/heater_supply_limit.h"
#include "modules/sensors/fan_tach_input.h"
#include "modules/sensors/sensors_module.h"
#include "phototherapy_control.h"
#include "protocol/CommTask.h"
#include "settings.h"
#include "settings_keys.h"
#include "nvs_kv_store.h"
#include "system/power_rails.h"

namespace {

std::atomic<bool> s_bench_stall{false}; // actuatorsBenchStall()

const char *TAG = "ACT";

constexpr TickType_t kPeriod      = pdMS_TO_TICKS(10);
constexpr uint32_t kStackBytes    = 6144;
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
// What the control task wants stored: the helper task writes it.
struct StoreRequest {
  enum class Kind : uint8_t { Tachometer, LampSeed, HeaterLock, LampOvercurrent };
  Kind kind;
  uint8_t value;
};
constexpr UBaseType_t kStoreQueueLen = 4;
// A reading of the current of the lamp older than this is no reading (it is
// taken every 200 ms): five in a row missed.
constexpr uint32_t kLampReadingMaxAgeMs = 1000;

QueueHandle_t s_store        = nullptr; // StoreRequest waiting to be stored
FanSetup s_stored            = {};      // read at start-up; has_feedback is always true (PRB-51)
bool s_nvs_says_tach         = false;   // what is stored, for the current firmware to read
bool s_cold_start            = false;
bool s_readback              = false;   // set once at start-up
volatile bool s_shutting_down = false;  // the unit is restarting: every output off
float s_heater_max_amps      = 0.0f;    // stored limit of the current ramp of the heater

// Owned by the control task.
FanControl s_fan;
FanSpeed s_speed;
ActuatorBench s_bench;
FanSelfTest s_test;
HeaterControl s_heater;
HeaterSelfTest s_heater_test;
HeaterStuckDetector s_stuck;
HeaterLock s_lock; // begun at start-up, before the control task exists
HeaterColdTest s_cold_heater_test; // the same
// The lamp was off for too much current before this start (finding PRB-133).
// Read at start-up, given to the control of the lamp with the first order.
bool s_lamp_over_kept = false;
HumidifierControl s_humidifier;
PhototherapyControl s_lamp;

portMUX_TYPE s_mux       = portMUX_INITIALIZER_UNLOCKED; // guards what follows
ActuatorsStatus s_status = {};
struct Diag {
  uint32_t cycles;
  uint32_t cycle_us_last;
  uint32_t cycle_us_max;
  uint32_t interlocks;
  uint32_t logs_dropped;
  uint32_t tests;
  uint32_t heater_tests;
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

// gpio_get_level() of a pad whose input is off gives 0 whatever the pin does,
// and the checks of the heater pin and the lamp pin would pass without
// checking anything.
bool readable(gpio_num_t pin)
{
  gpio_io_config_t io = {};
  return gpio_get_io_config(pin, &io) == ESP_OK && io.ie;
}

// `heater_duty` and `lamp_duty` are already 0 unless the enable was up in the
// cycle before.
void applyOutputs(uint32_t supply_duty, uint32_t ctl_duty, uint32_t heater_duty,
                  uint32_t lamp_duty, bool enable, bool was_enabled)
{
  if (enable && !was_enabled) {
    // Switching on: the fan finds its speed input already set when it gets
    // its supply, the heater its switch open and the lamp its dimming at 0.
    heaterPwmWrite(0);
    lampPwmWrite(0);
    fanPwmWrite(supply_duty, ctl_duty);
    gpio_set_level(ACTUATORS_EN, 1);
    return;
  }
  if (enable) {
    fanPwmWrite(supply_duty, ctl_duty);
    heaterPwmWrite(heater_duty);
    lampPwmWrite(lamp_duty);
  } else {
    heaterPwmWrite(0);
    lampPwmWrite(0);
    gpio_set_level(ACTUATORS_EN, 0);
    fanPwmWrite(0, 0);
  }
}

// The supply switch of the humidifier (TPS2553), active high.
void humidifierWrite(bool on)
{
  gpio_set_level(USB_EN, on ? 1 : 0);
}

// The overload line of that switch: open drain, active low.
bool humidifierFault(void)
{
  return gpio_get_level(USB_FAULT) == 0;
}

// Before a restart by software (esp_restart: a firmware update, the bench).
// A software reset does not reset the PWM peripheral nor the pins: without
// this the heater would keep its duty, with the enable up, until the next
// start-up sets them again (about 1 s). A panic or the task watchdog do not
// pass through here: for those there is only that next start-up.
void shutdownOutputs(void)
{
  s_shutting_down = true;
  vTaskDelay(kPeriod * 3); // the control task takes its outputs down itself
  heaterPwmForceOff();
  lampPwmForceOff();
  humidifierWrite(false);
  gpio_set_level(ACTUATORS_EN, 0);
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
  if (r.feedback_decided && !r.has_feedback) {
    say(ESP_LOG_ERROR, "fan test: FAIL, NO SPEED READING. The tachometer is mandatory: check the "
                       "fan and its tachometer wire");
  } else if (r.rpm_low) {
    say(ESP_LOG_ERROR, "fan test: FAIL, %.0f rpm below %.0f", r.rpm, kFanTestMinRpm);
  }
  if (r.loop_checked) {
    say(r.outlet_blocked ? ESP_LOG_ERROR : ESP_LOG_INFO, "fan test: duty %.1f to hold %.0f rpm%s",
        r.loop_duty, kFanTargetRpm, r.outlet_blocked ? ": AIR OUTLET BLOCKED?" : "");
  }
}

void reportHeaterTest(const HeaterTestReport &r)
{
  if (r.stopped) {
    say(ESP_LOG_WARN, "heater test STOPPED after %u ms at full duty: the heater was not judged",
        static_cast<unsigned>(r.on_ms));
  } else if (r.no_monitor) {
    say(ESP_LOG_ERROR, "heater test: NO CURRENT READING, the heater cannot be vouched for");
  } else if (r.current_low) {
    say(ESP_LOG_ERROR, "heater test: FAIL, current %.2f A below %.1f A (no heater, or open wiring)",
        static_cast<double>(r.amps), static_cast<double>(kHeaterTestMinA));
  } else if (r.current_high) {
    say(ESP_LOG_ERROR, "heater test: FAIL, current %.2f A above %.1f A",
        static_cast<double>(r.amps), static_cast<double>(kHeaterTestMaxA));
  } else {
    say(ESP_LOG_INFO, "heater test: current %.2f A (offset %.3f A), %u ms at full duty",
        static_cast<double>(r.amps), static_cast<double>(r.offset_a),
        static_cast<unsigned>(r.on_ms));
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
  bool fan_test_is_cold = false;        // the fan test in course is the one of the cold start
  uint32_t declare_mask = 0;            // what the test found, still to be told to the alarms

  bool heater_test_wanted  = false;
  bool heater_test_is_cold = false; // asked by the cold start, not by the bench
  bool heater_cold_running = false; // the heater test in course is the one of the cold start
  bool was_lock_active     = s_lock.active();
  bool was_heater_testing  = false;
  bool was_regulating      = false;
  bool was_air_loop        = false;
  bool was_skin_loop       = false;
  bool was_no_reading      = false;
  bool was_heating         = false;
  bool was_heater_stuck    = false;
  uint32_t was_bench_heat  = 0;
  int was_supply           = -1;
  bool was_hum_regulating  = false;
  bool was_hum_no_reading  = false;
  bool was_hum_cut         = false;
  bool was_bench_hum       = false;
  bool was_hum_written     = false;
  uint32_t hum_switch_ons  = 0;
  uint32_t heater_zero_cycles = 2; // cycles in a row with duty 0 written to the heater
  uint32_t lamp_zero_cycles   = 2; // the same, of the lamp
  bool was_lamp_ordered    = false;
  bool was_lamp_lit        = false;
  bool was_lamp_cut        = false;
  bool was_lamp_over       = false;
  bool lamp_over_given     = false; // s_lamp_over_kept handed to the control of the lamp
  bool was_lamp_fault      = false;
  uint32_t was_bench_lamp  = 0;
  uint32_t lamp_seeds      = 0;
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
      if (order.heattest) {
        heater_test_wanted  = true;
        heater_test_is_cold = false;
      }
      if (order.stucktest) {
        s_stuck.trip();
      }
      if (order.lockclear) {
        s_lock.clearFromBench();
        say(ESP_LOG_WARN, "bench: stored lock of the heater LIFTED");
      }
      say(ESP_LOG_WARN, "bench: order taken (fan %s%s%s%s%s), %u s",
          s_bench.fanOn() ? "ON" : "follows the unit", order.selftest ? ", fan test" : "",
          order.heattest ? ", heater test" : order.stucktest ? ", STUCK HEATER TEST" : "",
          !order.has_hum ? "" : order.hum_on ? ", humidifier ON" : ", humidifier off",
          !order.has_lamp ? "" : order.lamp_duty != 0 ? ", LAMP ON" : ", lamp off",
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

    const HmiLinkStatus hmi       = CommunicationHost_Status();
    const SensorsSnapshot sensors = sensorsSnapshot();
    const AlarmsStatus alarms     = alarmsStatus();

    const bool unit = unitOrdersFan(hmi);
    // The heater never without the fan: its start-up test brings the fan too.
    const bool fan_wanted = s_bench.fanOn() || unit || s_heater_test.running();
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
        fan_test_is_cold = cold_test;
        cold_test        = false;
        s_test.start(s_stored, now);
        say(ESP_LOG_INFO, "fan test started");
        portENTER_CRITICAL(&s_mux);
        s_diag.tests++;
        portEXIT_CRITICAL(&s_mux);
      }
    }
    FanTestDrive drive = {};
    if (s_test.running()) {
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
      // The unit is never taken as "without tachometer" (finding PRB-51): no
      // speed is a fan failure, declared below. Only a tachometer seen is
      // stored, where the current firmware keeps its own answer.
      if (r.feedback_decided && r.has_feedback && !s_nvs_says_tach) {
        const StoreRequest value = {StoreRequest::Kind::Tachometer, 1};
        if (xQueueSend(s_store, &value, 0) == pdTRUE) {
          s_nvs_says_tach = true;
        } else {
          say(ESP_LOG_ERROR, "fan test: the tachometer result could NOT be queued for storage");
        }
      }
      if (r.fanFailure()) {
        declare_mask |= 1u << ALARM_FAN_FAILURE;
      }
      if (r.outlet_blocked) {
        declare_mask |= 1u << ALARM_AIR_OUTLET_BLOCKED;
      }
      if (fan_test_is_cold) {
        // The heater is only tested with a fan that has just shown it works.
        if (r.fanFailure() || r.outlet_blocked) {
          // It stays owed (finding PRB-125, heater_cold_test.h): no heat until
          // the fan is seen turning well and the heater has been tested.
          say(ESP_LOG_ERROR, "heater test NOT DONE: the fan did not pass its test. It stays owed, "
                             "and the control gives no heat until it is done");
          s_lock.onColdTestEnded(false);
        } else {
          heater_test_wanted  = true;
          heater_test_is_cold = true;
        }
      }
      fan_test_is_cold = false;
    }
    was_testing = testing;

    // --- The heater --------------------------------------------------------
    // What the unit is fed from, and the top duty that allows.
    const bool vbus_fresh = sensors.charger_ok_ms != 0 &&
                            alarmStampAgeMs(sensors.charger_ok_ms, now) <
                                HEATER_SUPPLY_VBUS_MAX_AGE_MS;
    const HeaterSupply supply =
        heater_supply_classify(mainsPresentPin(), vbus_fresh, sensors.charger.vbus_mv);
    const uint32_t supply_cap = heater_supply_max_pwm(supply, static_cast<uint16_t>(kHeaterPwmMax));
    if (static_cast<int>(supply) != was_supply) {
      was_supply = static_cast<int>(supply);
      say(ESP_LOG_INFO, "heater supply: %s, top duty %u of %d", heater_supply_name(supply),
          static_cast<unsigned>(supply_cap), kHeaterPwmMax);
    }
    // Without the alarm task there is nobody to cut the heater: no heat.
    const bool heater_cut = !alarms.running || alarms.heater_must_cut;

    HeaterInputs hin = {};
    hin.control_on   = hmi.has_cmd && hmi.temperature_control;
    hin.air_mode     = (hmi.control_mode != 0);
    hin.setpoint_c   = static_cast<double>(hmi.desired_temperature);
    // A sensor gives its last good reading for as long as its alarm takes it
    // as read (one failed reading among good ones is not a lost sensor; the
    // current firmware keeps the last value for ever). Past that it gives no
    // temperature at all, and the heater control does not regulate with it.
    // The age through alarmStampAgeMs(): `now` is taken at the top of the
    // cycle, and a reading stamped by the sensor task after that would
    // otherwise look 49 days old for this cycle (no heat, and the line of
    // the lost reading in the log).
    const double no_temperature = static_cast<double>(NAN);
    const bool air_read  = sensors.air_ok_ms != 0 &&
                           alarmStampAgeMs(sensors.air_ok_ms, now) < kAirSensorStaleMs;
    const bool skin_read = sensors.skin_ok_ms != 0 &&
                           alarmStampAgeMs(sensors.skin_ok_ms, now) < kSkinSensorStaleMs;
    hin.air_c  = air_read ? static_cast<double>(sensors.air_c) : no_temperature;
    hin.skin_c = skin_read ? static_cast<double>(sensors.skin_c) : no_temperature;
    // Nor while a fault of the heater found before a restart stands
    // (heater_lock.h): the start-up test is not held back by it. Nor while
    // the test of a cold start is still owed (heater_cold_test.h).
    hin.must_cut     = heater_cut || s_lock.active() || s_cold_heater_test.owed();
    hin.current_seq  = sensors.system_samples;
    hin.current_a    = sensors.system_a;
    hin.max_amps     = s_heater_max_amps;
    hin.supply_cap   = supply_cap;
    const HeaterOutputs heater = s_heater.update(hin, now);

    // Its start-up test: after the fan test of a cold start, or when the
    // bench asks. Never over a heater in use.
    // A bench order obeys the stored current limit, as the control does with
    // its ramp: this heater takes more current as it warms up (7.5 A at first,
    // 12 A and rising after 30 s at full duty, bench of 2026-12-14).
    if (s_bench.heatDuty() != 0 && s_heater_max_amps > 0.0f &&
        sensors.system_a > s_heater_max_amps) {
      s_bench.stopHeat();
      say(ESP_LOG_ERROR, "bench: heater order STOPPED, %.1f A above the limit of %.1f A",
          static_cast<double>(sensors.system_a), static_cast<double>(s_heater_max_amps));
    }
    const uint32_t bench_heat = s_bench.heatDuty();
    if (heater_test_wanted && !s_heater_test.running() && !testing) {
      if (!heaterPwmReady()) {
        heater_test_wanted = false;
        say(ESP_LOG_ERROR, "heater test NOT POSSIBLE: its output is not usable");
        if (heater_test_is_cold) {
          s_lock.onColdTestEnded(false);
          s_cold_heater_test.onVerdict(); // the fault declared below is the verdict
        }
        declare_mask |= 1u << ALARM_HEATER_FAULT;
        if (!s_stored.has_feedback) {
          declare_mask |= 1u << ALARM_FAN_FAILURE;
        }
      } else if (!heater_test_is_cold && (heater.regulating || bench_heat != 0)) {
        heater_test_wanted = false;
        say(ESP_LOG_WARN, "heater test refused: the heater is in use");
      } else if (alarms.running) { // else: asked again in the next cycle
        heater_test_wanted  = false;
        heater_cold_running = heater_test_is_cold;
        s_heater_test.start(now);
        say(ESP_LOG_INFO, "heater test started");
        portENTER_CRITICAL(&s_mux);
        s_diag.heater_tests++;
        portEXIT_CRITICAL(&s_mux);
      }
    }
    uint32_t heater_test_duty = 0;
    if (s_heater_test.running()) {
      HeaterTestInputs tin = {};
      tin.amps_seq         = sensors.heater_samples;
      tin.amps             = sensors.heater_a;
      // The heater may not be on, or its current would say nothing.
      tin.stop = heater_cut || was_interlock ||
                 (s_heater_test.phase() == HeaterTestPhase::Current && !enabled);
      heater_test_duty = s_heater_test.update(tin, now);
    }
    const bool heater_testing = s_heater_test.running();
    if (was_heater_testing && !heater_testing) {
      const HeaterTestReport &r = s_heater_test.report();
      reportHeaterTest(r);
      if (heater_cold_running) {
        // Only this lifts a fault of the heater kept from before: the test
        // of a cold start, passed (findings PRB-42 and PRB-88).
        heater_cold_running = false;
        s_lock.onColdTestEnded(r.passed());
        // A test that was stopped (an alarm cut the heater, the enable went
        // down) judged nothing: it stays owed (finding PRB-125).
        if (r.stopped) {
          say(ESP_LOG_ERROR, "heater test stopped before it judged the heater: it stays owed, "
                             "and the control gives no heat until it is done");
        } else {
          s_cold_heater_test.onVerdict();
        }
      }
      if (r.heaterFault()) {
        declare_mask |= 1u << ALARM_HEATER_FAULT;
        // disableFanOnUnverifiedHeaterFault(): without a tachometer nothing
        // would notice a stopped fan, so the unit is left without fan too.
        if (!s_stored.has_feedback) {
          declare_mask |= 1u << ALARM_FAN_FAILURE;
        }
      }
    }
    was_heater_testing = heater_testing;
    // A heater that takes current with duty 0 written to it (finding PRB-86):
    // its switch failed short, and only the common enable can stop it. Looked
    // at in the total current of the board, in every cycle and whatever the
    // unit is doing. Kept until the unit is switched off and on.
    HeaterStuckInputs kin = {};
    kin.heater_off        = heater_zero_cycles >= 1; // what the last cycle wrote
    kin.current_seq       = sensors.system_samples;
    kin.current_a         = sensors.system_a;
    const bool heater_stuck = s_stuck.update(kin, now);
    if (heater_stuck && !was_heater_stuck) {
      declare_mask |= 1u << ALARM_HEATER_STUCK_ON;
      say(ESP_LOG_ERROR,
          "HEATER ON BY ITSELF: %.1f A with duty 0 written to it (limit %.1f A). ACTUATORS "
          "DISABLED until the unit is switched off and on",
          static_cast<double>(s_stuck.tripAmps()), static_cast<double>(kHeaterStuckAmps));
    }
    was_heater_stuck = heater_stuck;
    // The faults of the heater that outlive a restart (heater_lock.h). What
    // was kept from before a restart is declared again, with the fan failure
    // that goes with a heater fault in a unit without tachometer; what is
    // declared now is kept.
    const uint32_t kept = s_lock.takeAlarmsToDeclare();
    if (kept != 0) {
      declare_mask |= kept;
      if ((kept & (1u << ALARM_HEATER_FAULT)) && !s_stored.has_feedback) {
        declare_mask |= 1u << ALARM_FAN_FAILURE;
      }
      say(ESP_LOG_ERROR,
          "HEATER FAULT KEPT FROM BEFORE THE RESTART (lock 0x%02x): declared again. Switch the "
          "unit off, check the heater and switch it on",
          static_cast<unsigned>(s_lock.bits()));
    }
    if (declare_mask & (1u << ALARM_HEATER_FAULT)) {
      s_lock.onAlarm(ALARM_HEATER_FAULT);
    }
    if (declare_mask & (1u << ALARM_HEATER_STUCK_ON)) {
      s_lock.onAlarm(ALARM_HEATER_STUCK_ON);
    }
    if (s_lock.dirty()) {
      const StoreRequest value = {StoreRequest::Kind::HeaterLock, s_lock.bits()};
      if (xQueueSend(s_store, &value, 0) == pdTRUE) { // else: asked again in the next cycle
        s_lock.stored();
      }
    }
    if (was_lock_active && !s_lock.active()) {
      say(ESP_LOG_WARN, "heater lock lifted: nothing is kept for the next restart");
    }
    was_lock_active = s_lock.active();
    // The alarm task may not be up yet on a cold start: asked again until taken.
    for (int id = ALARM_NONE + 1; declare_mask != 0 && id < ALARM_COUNT; ++id) {
      if ((declare_mask & (1u << id)) && alarmsDeclare(static_cast<AlarmId>(id))) {
        declare_mask &= ~(1u << id);
      }
    }

    const FanSetup setup      = s_bench.setup(s_stored);
    FanInputs in              = {};
    // The test of the fan has the fan to itself; the one of the heater brings
    // the fan on from its first cycle.
    in.commanded              = (fan_wanted || heater_testing) && !testing;
    in.must_cut               = alarms.running && alarms.fan_must_cut;
    in.rpm                    = rpm;
    const FanOutputs fan      = s_fan.update(setup, in, now);

    // The test of the heater that the cold start still owes: asked for again
    // once nothing cuts the heater and the fan has shown that it turns
    // (finding PRB-125, heater_cold_test.h). Started in the next cycle.
    // The speed is the one below which the fan failure is declared: a fan
    // between that and the speed that withdraws the alarm raises nothing, and
    // would leave the unit without heat and without a word.
    const bool tests_idle = !test_wanted && !testing && !heater_test_wanted && !heater_testing;
    if (s_cold_heater_test.retry(tests_idle && !heater_cut, fan.energised && rpm >= kFanMinRpm,
                                 now)) {
      heater_test_wanted  = true;
      heater_test_is_cold = true;
      say(ESP_LOG_WARN, "heater test owed since the cold start: asked for again, the fan turns");
    }

    // The common enable: up while the fan is ordered (as turnFans() of the
    // current firmware, which does not look at the alarms) or under test, and
    // only with the heater pin and the lamp pin low whenever they should be:
    // read back from the pad, not from what was last written.
    const bool heater_pin_stuck = heater_zero_cycles >= 2 && heaterPwmPinLevel() != 0;
    const bool lamp_pin_stuck   = lamp_zero_cycles >= 2 && lampPwmPinLevel() != 0;
    // The decision is in common_enable.h, with its own tests: the stuck
    // heater (SWR-01), the stored lock (SWR-06) and the alarms that cut the fan
    // (SWR-02, finding PRB-47) all end there.
    CommonEnableInputs en = {};
    en.fan_commanded      = fan.commanded;
    en.fan_testing        = testing;
    en.heater_pin_stuck   = heater_pin_stuck;
    en.lamp_pin_stuck     = lamp_pin_stuck;
    en.heater_stuck       = heater_stuck;
    en.lock_holds         = s_lock.holdsEnable();
    en.fan_must_cut       = in.must_cut;
    en.fan_pwm_ready      = fanPwmReady();
    en.readback_ok        = s_readback;
    en.shutting_down      = s_shutting_down;
    const CommonEnableDecision decision = commonEnableDecide(en);
    const bool interlock                = decision.interlock;
    const bool enable                   = decision.enable;
    const uint32_t supply_written = !enable ? 0 : testing ? drive.supply_duty : fan.supply_duty;
    const uint32_t ctl_written    = !enable ? 0 : testing ? drive.ctl_duty : fan.ctl_duty;

    // The duty of the heater: that of its test, of the bench or of the
    // control, in that order. It reaches the pin only with the enable up
    // since the cycle before, and never during the test of the fan.
    uint32_t heater_duty = 0;
    if (heater_testing) {
      heater_duty = heater_test_duty;
    } else if (bench_heat != 0) {
      heater_duty = (heater_cut || s_lock.active()) ? 0 : bench_heat;
    } else {
      // The control never goes past the cap of the supply, whatever it says.
      heater_duty = (heater.duty > supply_cap) ? supply_cap : heater.duty;
    }
    // A second barrier for PRB-01: the heater gets power only while the fan
    // does (IEC 60601-2-19, 201.12.3.101). The alarms already cut it whenever
    // they cut the fan; this holds even if that list changes.
    const bool heater_may_run = enable && enabled && !testing && heaterPwmReady() && fan.energised;
    const uint32_t heater_written = heater_may_run ? heater_duty : 0;

    // --- The humidifier ----------------------------------------------------
    // Without the alarm task there is nobody to stop it: no mist.
    const bool hum_cut   = !alarms.running || alarms.humidifier_must_cut;
    const bool usb_fault = humidifierFault();
    HumidifierInputs uin = {};
    uin.control_on       = hmi.has_cmd && hmi.humidity_control;
    uin.setpoint_pct     = static_cast<double>(hmi.desired_humidity);
    uin.humidity_pct     = static_cast<double>(sensors.humidity_pct);
    // The humidity comes with the air temperature: the same age limit.
    uin.reading_valid = sensors.humidity_ok_ms != 0 &&
                        alarmStampAgeMs(sensors.humidity_ok_ms, now) < kAirSensorStaleMs;
    uin.must_cut      = hum_cut;
    // The line only speaks of the humidifier while its switch is closed.
    uin.usb_fault               = usb_fault && was_hum_written;
    const HumidifierOutputs hum = s_humidifier.update(uin, now);
    if (s_bench.humOn() && usb_fault && was_hum_written) {
      s_bench.stopHum();
      say(ESP_LOG_ERROR, "bench: humidifier order STOPPED, overload of its connector (USB_FAULT)");
    }
    const bool bench_hum = s_bench.humOn();
    // The order of the bench, or what the control says. Only with the common
    // enable up since the cycle before: the fan is then running.
    const bool hum_wanted  = bench_hum ? !hum_cut : hum.on;
    const bool hum_written = hum_wanted && enable && enabled && !testing;

    // --- The phototherapy lamp -----------------------------------------------
    // Without the alarm task there is nobody to stop it: no light.
    const bool lamp_cut = !alarms.running || alarms.lamp_must_cut;
    // The order of the bench is open loop and ends above its current limit.
    if (s_bench.lampDuty() != 0 && sensors.lamp_a > kLampBenchMaxA) {
      s_bench.stopLamp();
      say(ESP_LOG_ERROR, "bench: lamp order STOPPED, %.3f A above the limit of %.2f A",
          static_cast<double>(sensors.lamp_a), static_cast<double>(kLampBenchMaxA));
    }
    const uint32_t bench_lamp = s_bench.lampDuty();
    // Only with the common enable up since the cycle before: the fan is then
    // running and the lamp has its supply.
    const bool lamp_may_run  = enable && enabled && !testing && lampPwmReady();
    const bool lamp_ordered  = hmi.has_cmd && hmi.phototherapy_requested;
    PhototherapyInputs lin   = {};
    lin.ordered_on           = lamp_ordered;
    lin.must_cut             = lamp_cut;
    // While the bench holds the lamp the loop does not see it lit: it must
    // not move on a current it does not command, and when the bench lets go
    // it starts as from off, with its settling time.
    lin.may_run              = lamp_may_run && bench_lamp == 0;
    lin.current_a            = sensors.lamp_a;
    lin.sample_seq           = sensors.lamp_samples;
    lin.monitor_answering    = sensors.lamp_ok_ms != 0 &&
                               alarmStampAgeMs(sensors.lamp_ok_ms, now) < kLampReadingMaxAgeMs;
    // What the store kept of the cut for too much current, for a phototherapy
    // that this start resumes: given with the resumed order, not before (an
    // update() without an order would take it as ordered off and drop it).
    if (!lamp_over_given && hmi.has_cmd) {
      lamp_over_given = true;
      s_lamp.setStoredOvercurrent(s_lamp_over_kept);
      if (s_lamp_over_kept && lamp_ordered) {
        say(ESP_LOG_ERROR, "LAMP KEPT OFF: it was off for too much current before this restart. "
                           "It stays off until the phototherapy is ordered off");
      }
    }
    const PhototherapyOutputs lamp = s_lamp.update(lin, now);
    if (lamp.save_overcurrent) {
      const StoreRequest over = {StoreRequest::Kind::LampOvercurrent,
                                 static_cast<uint8_t>(lamp.overcurrent ? 1 : 0)};
      if (xQueueSend(s_store, &over, 0) != pdTRUE) {
        say(ESP_LOG_ERROR, "lamp: its cut for too much current (%d) could NOT be queued for storage",
            lamp.overcurrent ? 1 : 0);
      }
    }
    const uint32_t lamp_duty       = (bench_lamp != 0) ? (lamp_cut ? 0 : bench_lamp) : lamp.duty;
    const uint32_t lamp_written    = lamp_may_run ? lamp_duty : 0;
    // A lamp whose output could not be set up never lights, and its control
    // never sees it lit: without this an ordered phototherapy would stay dark
    // with no alarm at all.
    const bool lamp_fault = lamp.fault || (lamp_ordered && !lamp_cut && !lampPwmReady());
    if (lamp.save_seed) {
      const StoreRequest seed = {StoreRequest::Kind::LampSeed, lamp.intensity};
      if (xQueueSend(s_store, &seed, 0) == pdTRUE) {
        lamp_seeds++;
      } else {
        say(ESP_LOG_ERROR, "lamp: the working PWM %u could NOT be queued for storage",
            static_cast<unsigned>(lamp.intensity));
      }
    }

    applyOutputs(supply_written, ctl_written, heater_written, lamp_written, enable, enabled);
    humidifierWrite(hum_written);
    enabled = enable;
    if (heater_written != 0) {
      heater_zero_cycles = 0;
    } else if (heater_zero_cycles < 2) {
      heater_zero_cycles++;
    }
    if (lamp_written != 0) {
      lamp_zero_cycles = 0;
    } else if (lamp_zero_cycles < 2) {
      lamp_zero_cycles++;
    }

    if (interlock && !was_interlock) {
      say(ESP_LOG_ERROR, "ACTUATORS NOT ENABLED: heater pin %d, lamp pin %d (both must read 0 at duty 0)",
          heaterPwmPinLevel(), lampPwmPinLevel());
    }
    if (lamp_ordered != was_lamp_ordered) {
      say(ESP_LOG_INFO, "the display %s the phototherapy", lamp_ordered ? "orders" : "no longer orders");
    }
    if ((lamp_written != 0) != was_lamp_lit) {
      say(ESP_LOG_INFO, "lamp output %s (duty %u)", lamp_written != 0 ? "ON" : "off",
          static_cast<unsigned>(lamp_written));
    }
    if (lamp.overcurrent != was_lamp_over) {
      if (lamp.overcurrent) {
        say(ESP_LOG_ERROR,
            "LAMP OFF: %.2f A, above its limit of %.1f A. It stays off until the phototherapy "
            "is ordered off",
            static_cast<double>(s_lamp.overcurrentAmps()),
            static_cast<double>(kPhotoOvercurrentA));
      } else {
        say(ESP_LOG_WARN, "lamp: the cut for too much current is over");
      }
    }
    if (lamp.cut != was_lamp_cut) {
      say(ESP_LOG_WARN, "the alarms %s the lamp", lamp.cut ? "STOP" : "no longer stop");
    }
    if (lamp_fault != was_lamp_fault) {
      say(lamp_fault ? ESP_LOG_ERROR : ESP_LOG_INFO, "lamp: %s (%.3f A at duty %u)",
          !lamp_fault ? "no fault any more"
          : lamp.overcurrent ? "TOO MUCH CURRENT, lamp fault"
          : lampPwmReady() ? "NO CURRENT, lamp fault" : "OUTPUT NOT USABLE, lamp fault",
          static_cast<double>(sensors.lamp_a), static_cast<unsigned>(lamp_written));
    }
    if (bench_lamp != was_bench_lamp) {
      if (bench_lamp != 0) {
        say(ESP_LOG_WARN, "bench: lamp at duty %u for %u s", static_cast<unsigned>(bench_lamp),
            static_cast<unsigned>((s_bench.lampLeftMs(now) + 999u) / 1000u));
      } else {
        say(ESP_LOG_WARN, "bench: lamp order over");
      }
    }
    was_lamp_ordered = lamp_ordered;
    was_lamp_lit     = (lamp_written != 0);
    was_lamp_cut     = lamp.cut;
    was_lamp_over    = lamp.overcurrent;
    was_lamp_fault   = lamp_fault;
    was_bench_lamp   = bench_lamp;
    if (heater.regulating != was_regulating) {
      if (heater.regulating) {
        say(ESP_LOG_INFO, "temperature control ON: %s, set point %.1f C",
            hin.air_mode ? "air" : "skin", hin.setpoint_c);
      } else {
        say(ESP_LOG_INFO, "temperature control off");
      }
    } else if (heater.regulating &&
               (heater.air_loop != was_air_loop || heater.skin_loop != was_skin_loop)) {
      say(ESP_LOG_INFO, "temperature control: now the %s loop alone, set point %.1f C, soft start",
          heater.air_loop ? "air" : "skin", hin.setpoint_c);
    }
    if (heater.no_reading != was_no_reading) {
      say(heater.no_reading ? ESP_LOG_ERROR : ESP_LOG_INFO, "temperature control: %s",
          heater.no_reading ? "NO TEMPERATURE TO REGULATE WITH, heater off" : "temperature back");
    }
    if (bench_heat != was_bench_heat) {
      if (bench_heat != 0) {
        say(ESP_LOG_WARN, "bench: heater at duty %u for %u s", static_cast<unsigned>(bench_heat),
            static_cast<unsigned>((s_bench.heatLeftMs(now) + 999u) / 1000u));
      } else {
        say(ESP_LOG_WARN, "bench: heater order over");
      }
    }
    if ((heater_written != 0) != was_heating) {
      say(ESP_LOG_INFO, "heater output %s (duty %u, top of the ramp %d)",
          heater_written != 0 ? "ON" : "off", static_cast<unsigned>(heater_written),
          heater.ramp_max);
    }
    if (hum.regulating != was_hum_regulating) {
      if (hum.regulating) {
        say(ESP_LOG_INFO, "humidity control ON: set point %.0f %%RH, now %.1f %%RH",
            uin.setpoint_pct, uin.humidity_pct);
      } else {
        say(ESP_LOG_INFO, "humidity control off");
      }
    }
    if (hum.trip_now) {
      say(ESP_LOG_ERROR, "HUMIDIFIER OVERLOAD (USB_FAULT): humidity control stopped until it is "
                         "switched off and on");
    }
    if (hum.no_reading != was_hum_no_reading) {
      say(hum.no_reading ? ESP_LOG_ERROR : ESP_LOG_INFO, "humidity control: %s",
          hum.no_reading ? "NO HUMIDITY TO REGULATE WITH, humidifier off" : "humidity back");
    }
    if (hum.cut != was_hum_cut) {
      say(ESP_LOG_WARN, "the alarms %s the humidifier", hum.cut ? "STOP" : "no longer stop");
    }
    if (bench_hum != was_bench_hum) {
      if (bench_hum) {
        say(ESP_LOG_WARN, "bench: humidifier on for %u s",
            static_cast<unsigned>((s_bench.humLeftMs(now) + 999u) / 1000u));
      } else {
        say(ESP_LOG_WARN, "bench: humidifier order over");
      }
    }
    // Its switch closes and opens every 5 s while it regulates: counted, not
    // written to the log.
    if (hum_written && !was_hum_written) {
      hum_switch_ons++;
    }
    was_hum_regulating = hum.regulating;
    was_hum_no_reading = hum.no_reading;
    was_hum_cut        = hum.cut;
    was_bench_hum      = bench_hum;
    was_hum_written    = hum_written;
    was_regulating = heater.regulating;
    was_air_loop   = heater.air_loop;
    was_skin_loop  = heater.skin_loop;
    was_no_reading = heater.no_reading;
    was_bench_heat = bench_heat;
    was_heating    = (heater_written != 0);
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
    s_status.heater_stuck   = heater_stuck;
    s_status.heater_stuck_a = s_stuck.tripAmps();
    s_status.heater_lock    = s_lock.bits();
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
    s_status.heater_pwm_ready   = heaterPwmReady();
    s_status.heater             = heater;
    s_status.heater_written     = heater_written;
    s_status.heater_supply      = static_cast<uint8_t>(supply);
    s_status.heater_cap         = supply_cap;
    s_status.bench_heat         = bench_heat;
    s_status.bench_heat_left_ms = s_bench.heatLeftMs(now);
    s_status.heater_test_phase  = s_heater_test.phase();
    s_status.heater_test        = s_heater_test.report();
    s_status.heater_test_owed   = s_cold_heater_test.owed();
    s_status.humidifier            = hum;
    s_status.humidifier_written    = hum_written;
    s_status.usb_fault             = usb_fault;
    s_status.bench_hum             = bench_hum;
    s_status.bench_hum_left_ms     = s_bench.humLeftMs(now);
    s_status.humidifier_switch_ons = hum_switch_ons;
    s_status.lamp_pwm_ready        = lampPwmReady();
    s_status.lamp_ordered          = lamp_ordered;
    s_status.lamp                  = lamp;
    s_status.lamp_fault            = lamp_fault;
    s_status.lamp_written          = lamp_written;
    s_status.bench_lamp            = bench_lamp;
    s_status.bench_lamp_left_ms    = s_bench.lampLeftMs(now);
    s_status.lamp_seeds_stored     = lamp_seeds;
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

    if (s_bench_stall.load()) {
      // Stuck on purpose (actuatorsBenchStall): no more feeding.
      for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
      }
    }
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
    StoreRequest req = {};
    if (xQueueReceive(s_store, &req, 0) != pdTRUE) {
      continue;
    }
    if (req.kind == StoreRequest::Kind::Tachometer) {
      if (kv.setU8(settings_keys::NS_CFG, settings_keys::KEY_FAN_RPM_FEEDBACK, req.value) ==
          KvStatus::Ok) {
        ESP_LOGW(TAG, "stored: this unit has %s", req.value ? "a fan tachometer"
                                                           : "NO fan tachometer");
      } else {
        ESP_LOGE(TAG, "THE TACHOMETER RESULT COULD NOT BE STORED");
      }
    } else if (req.kind == StoreRequest::Kind::LampOvercurrent) {
      if (kv.setU8(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_OVER, req.value) ==
          KvStatus::Ok) {
        ESP_LOGW(TAG, "stored: lamp %s", req.value != 0 ? "off for too much current, kept for the "
                                                          "next restart"
                                                        : "free of its cut for too much current");
      } else {
        ESP_LOGE(TAG, "THE CUT OF THE LAMP COULD NOT BE STORED: A RESTART WOULD LOSE IT");
      }
    } else if (req.kind == StoreRequest::Kind::HeaterLock) {
      if (kv.setU8(settings_keys::NS_STATE, settings_keys::KEY_HEATER_LOCK, req.value) ==
          KvStatus::Ok) {
        ESP_LOGW(TAG, "stored: heater lock 0x%02x (%s)", static_cast<unsigned>(req.value),
                 req.value != 0 ? "kept for the next restart" : "none");
      } else {
        ESP_LOGE(TAG, "THE LOCK OF THE HEATER COULD NOT BE STORED: A RESTART WOULD LOSE IT");
      }
    } else {
      // The PWM that gives the target current, with the target it was found
      // for (photoPwmSeedSave() of the current firmware): a seed found for
      // another target is thrown away when read.
      const bool ok =
          kv.setU8(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_PWM, req.value) ==
              KvStatus::Ok &&
          kv.setU16(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_PWM_TGT,
                    settings_defaults::kPhotoTargetMa) == KvStatus::Ok;
      if (ok) {
        ESP_LOGI(TAG, "stored: working PWM of the lamp %u", static_cast<unsigned>(req.value));
      } else {
        ESP_LOGE(TAG, "THE WORKING PWM OF THE LAMP COULD NOT BE STORED");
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
  // What a fault of the heater left stored before this start (heater_lock.h).
  uint8_t kept_lock = 0;
  {
    NvsKvStore kv;
    const KvStatus got =
        kv.getU8(settings_keys::NS_STATE, settings_keys::KEY_HEATER_LOCK, &kept_lock);
    if (got != KvStatus::Ok) {
      kept_lock = 0;
    }
    if (got == KvStatus::Error) {
      ESP_LOGE(TAG, "THE STORED LOCK OF THE HEATER COULD NOT BE READ: taken as none");
    }
  }
  if (s_cold_start && !heaterLockColdStart(kept_lock, true, esp_reset_reason() == ESP_RST_BROWNOUT)) {
    // Nothing is resumed (the settings came with every therapy off): only the
    // start-up tests are left out, and the enable stays open.
    s_cold_start = false;
    ESP_LOGE(TAG, "RESTART BY BROWNOUT WITH THE STUCK HEATER KEPT: no start-up tests, the enable stays open");
  }
  s_lock.begin(kept_lock, s_cold_start);
  s_cold_heater_test.begin(s_cold_start);
  {
    NvsKvStore kv;
    uint8_t over = 0;
    const KvStatus got = kv.getU8(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_OVER, &over);
    // Not readable: taken as kept. The lamp of a resumed phototherapy then
    // stays off until it is ordered off and on, which costs one touch.
    const bool kept = (got == KvStatus::Ok && over != 0) || got == KvStatus::Error;
    if (got == KvStatus::Error) {
      ESP_LOGE(TAG, "THE STORED CUT OF THE LAMP COULD NOT BE READ: taken as cut");
    }
    // It only holds a phototherapy that this start resumes (the settings come
    // with it off after a cold start). Otherwise nothing is resumed, the next
    // order is a new one, and the mark is dropped here.
    s_lamp_over_kept = kept && restore_state && settings.phototherapy;
    if (kept && !s_lamp_over_kept) {
      if (kv.setU8(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_OVER, 0) == KvStatus::Ok) {
        ESP_LOGW(TAG, "the stored cut of the lamp is dropped: the phototherapy is not resumed");
      } else {
        ESP_LOGE(TAG, "THE STORED CUT OF THE LAMP COULD NOT BE DROPPED");
      }
    }
  }
  // The tachometer is mandatory (finding PRB-51): what the current firmware
  // stored about it no longer decides anything here.
  s_nvs_says_tach       = (settings.fanHasSpeedFeedback != 0);
  s_stored.has_feedback = true;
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
  s_heater_max_amps  = settings.heaterMaxPowerAmps;

  const bool heater_pwm = heaterPwmInit();
  const bool lamp_pwm   = lampPwmInit();
  // The working PWM of the last session, if it was found for this target.
  s_lamp.setStoredSeed(settings.phototherapyIntensity);
  if (esp_register_shutdown_handler(shutdownOutputs) != ESP_OK) {
    ESP_LOGE(TAG, "outputs will NOT be taken down before a restart");
  }
  humidifierWrite(false);
  s_readback            = readable(HEATER) && readable(PHOTOTHERAPY);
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
  s_store        = xQueueCreate(kStoreQueueLen, sizeof(StoreRequest));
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
           s_cold_start ? "cold start: fan and heater tests follow" : "resumed: no start-up tests");
  if (!s_nvs_says_tach) {
    ESP_LOGW(TAG, "stored as a unit WITHOUT fan tachometer: not obeyed, the tachometer is "
                  "mandatory. No speed will be a fan failure");
  }
  ESP_LOGI(TAG, "heater: PWM %s, current limit %.1f A", heater_pwm ? "ready" : "FAILED",
           static_cast<double>(s_heater_max_amps));
  if (s_lock.active()) {
    ESP_LOGE(TAG, "HEATER LOCK 0x%02x KEPT FROM BEFORE: %s", static_cast<unsigned>(s_lock.bits()),
             s_cold_start ? "no heat until the start-up test of the heater passes"
                          : "no heat until the unit is switched off and on and its test passes");
  }
  ESP_LOGI(TAG, "lamp: PWM %s, off, first duty %u (%s)", lamp_pwm ? "ready" : "FAILED",
           static_cast<unsigned>(settings.phototherapyIntensity != 0 ? settings.phototherapyIntensity
                                                                     : kPhotoInitialPwm),
           settings.phototherapyIntensity != 0 ? "stored" : "none stored: 40 %");
  ESP_LOGI(TAG, "humidifier: off, its switch reads %d%s, overload line %s",
           gpio_get_level(USB_EN), readable(USB_EN) ? "" : " (NOT READABLE)",
           humidifierFault() ? "ACTIVE" : "at rest");
}

ActuatorsStatus actuatorsStatus(void)
{
  portENTER_CRITICAL(&s_mux);
  const ActuatorsStatus copy = s_status;
  portEXIT_CRITICAL(&s_mux);
  return copy;
}

bool actuatorsBenchStall(void)
{
  if (actuatorsStatus().enable) {
    ESP_LOGW(TAG, "bench: stall refused, the actuators are enabled");
    return false;
  }
  ESP_LOGW(TAG, "bench: the control task stops feeding the task watchdog");
  s_bench_stall.store(true);
  return true;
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
  out.add("{\"running\":%s,\"enable\":%s,\"interlock\":%s,\"heater_stuck\":%s,"
          "\"heater_stuck_a\":%.2f,\"heater_lock\":%u,\"readback\":%s,\"heater_pin\":%d,"
          "\"lamp_pin\":%d,\"unit\":%s,\"bench\":%s,\"bench_left_s\":%u",
          yesNo(st.running), yesNo(st.enable), yesNo(st.interlock), yesNo(st.heater_stuck),
          static_cast<double>(st.heater_stuck_a), static_cast<unsigned>(st.heater_lock),
          yesNo(s_readback),
          heaterPwmPinLevel(), lampPwmPinLevel(), yesNo(st.unit_orders_fan),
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
  const HeaterOutputs &h = st.heater;
  out.add(",\"heater\":{\"pwm\":\"%s\",\"duty\":%u,\"regulating\":%s,\"air\":%s,\"skin\":%s,"
          "\"cut\":%s,\"capped\":%s,\"no_reading\":%s,\"pid_out\":%.2f,\"ramp_max\":%d,"
          "\"supply\":\"%s\",\"cap\":%u,\"max_a\":%.1f,\"bench\":%u,\"bench_left_s\":%u,"
          "\"monitor\":%s,\"monitor_lost\":%s",
          st.heater_pwm_ready ? "ok" : "FAILED", static_cast<unsigned>(st.heater_written),
          yesNo(h.regulating), yesNo(h.air_loop), yesNo(h.skin_loop), yesNo(h.cut), yesNo(h.capped),
          yesNo(h.no_reading), h.pid_output, h.ramp_max,
          heater_supply_name(static_cast<HeaterSupply>(st.heater_supply)),
          static_cast<unsigned>(st.heater_cap), static_cast<double>(s_heater_max_amps),
          static_cast<unsigned>(st.bench_heat),
          static_cast<unsigned>((st.bench_heat_left_ms + 999u) / 1000u),
          yesNo(sensors.heater_monitor_present), yesNo(sensors.heater_monitor_lost));
  if (sensorReadingFresh(sensors.heater_ok_ms)) {
    out.add(",\"v\":%.3f,\"a\":%.3f", static_cast<double>(sensors.heater_v),
            static_cast<double>(sensors.heater_a));
  } else {
    out.add(",\"v\":null,\"a\":null");
  }
  if (sensorReadingFresh(sensors.system_ok_ms)) {
    out.add(",\"sys_a\":%.3f}", static_cast<double>(sensors.system_a));
  } else {
    out.add(",\"sys_a\":null}");
  }
  const HeaterTestReport &ht = st.heater_test;
  out.add(",\"heater_test\":{\"runs\":%u,\"phase\":%u,\"done\":%s,\"stopped\":%s,\"fault\":%s,"
          "\"no_monitor\":%s,\"low\":%s,\"high\":%s,\"offset\":%.3f,\"a\":%.3f,\"on_ms\":%u,"
          "\"owed\":%s}",
          static_cast<unsigned>(diag.heater_tests), static_cast<unsigned>(st.heater_test_phase),
          yesNo(ht.done), yesNo(ht.stopped), yesNo(ht.heaterFault()), yesNo(ht.no_monitor),
          yesNo(ht.current_low), yesNo(ht.current_high), static_cast<double>(ht.offset_a),
          static_cast<double>(ht.amps), static_cast<unsigned>(ht.on_ms), yesNo(st.heater_test_owed));
  const HumidifierOutputs &u = st.humidifier;
  out.add(",\"humidifier\":{\"pin\":%d,\"on\":%s,\"regulating\":%s,\"cut\":%s,\"no_reading\":%s,"
          "\"tripped\":%s,\"fault_line\":%s,\"pid_ms\":%.0f,\"window_ms\":%u,\"bench\":%s,"
          "\"bench_left_s\":%u,\"switch_ons\":%u}",
          gpio_get_level(USB_EN), yesNo(st.humidifier_written), yesNo(u.regulating), yesNo(u.cut),
          yesNo(u.no_reading), yesNo(u.tripped), yesNo(st.usb_fault), u.pid_output_ms,
          static_cast<unsigned>(u.window_ms), yesNo(st.bench_hum),
          static_cast<unsigned>((st.bench_hum_left_ms + 999u) / 1000u),
          static_cast<unsigned>(st.humidifier_switch_ons));
  const PhototherapyOutputs &l = st.lamp;
  out.add(",\"lamp\":{\"pwm\":\"%s\",\"duty\":%u,\"ordered\":%s,\"lit\":%s,\"settling\":%s,"
          "\"cut\":%s,\"fault\":%s,\"overcurrent\":%s,\"intensity\":%u,\"bench\":%u,"
          "\"bench_left_s\":%u,"
          "\"seeds_stored\":%u",
          st.lamp_pwm_ready ? "ok" : "FAILED", static_cast<unsigned>(st.lamp_written),
          yesNo(st.lamp_ordered), yesNo(l.lit), yesNo(l.settling), yesNo(l.cut), yesNo(st.lamp_fault),
          yesNo(l.overcurrent),
          static_cast<unsigned>(l.intensity), static_cast<unsigned>(st.bench_lamp),
          static_cast<unsigned>((st.bench_lamp_left_ms + 999u) / 1000u),
          static_cast<unsigned>(st.lamp_seeds_stored));
  if (sensorReadingFresh(sensors.lamp_ok_ms)) {
    out.add(",\"v\":%.3f,\"a\":%.3f}", static_cast<double>(sensors.lamp_v),
            static_cast<double>(sensors.lamp_a));
  } else {
    out.add(",\"v\":null,\"a\":null}");
  }
  out.add(",\"cycles\":%u,\"cycle_us\":%u,\"cycle_us_max\":%u,\"interlocks\":%u,"
          "\"logs_dropped\":%u}",
          static_cast<unsigned>(diag.cycles), static_cast<unsigned>(diag.cycle_us_last),
          static_cast<unsigned>(diag.cycle_us_max), static_cast<unsigned>(diag.interlocks),
          static_cast<unsigned>(diag.logs_dropped));
  return (out.used < len) ? out.used : 0;
}
