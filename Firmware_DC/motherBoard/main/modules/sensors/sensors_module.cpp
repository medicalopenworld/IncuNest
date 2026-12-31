#include "modules/sensors/sensors_module.h"

#include <cmath>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "alarm_detectors.h"
#include "battery_persist.h"
#include "charger_config.h"
#include "charger_silence.h"
#include "charger_supervisor.h"
#include "config/board.h"
#include "debug/board_state.h"
#include "drivers/bq25730.h"
#include "drivers/sensirion.h"
#include "system/i2c_bus.h"
#include "modules/control/battery_gauge.h"
#include "modules/control/mains_detector.h"
#include "modules/sensors/room_sensor.h"
#include "protocol.h"
#include "system/board_sensors.h"
#include "nvs_kv_store.h"
#include "system/power_rails.h"

namespace {

const char *TAG = "SENS";

constexpr TickType_t kPeriod      = pdMS_TO_TICKS(200); // skin probe: 5 readings a second
constexpr int kRoomEvery          = 5;                  // air sensor: one a second
// 4096 until block B5; since then this task also writes the charger (with its
// lines of log) and stores the percentage of the battery gauge in the NVS.
// What is left free is in /debug/state (charging.stack_free).
constexpr uint32_t kStackBytes = 6144;
constexpr UBaseType_t kPriority   = 4;

SemaphoreHandle_t s_lock = nullptr;
SensorsSnapshot s_snapshot = {};
bool s_room_present        = false;
SkinChain s_skin;            // owned by the sensors task
SkinCalibration s_skin_cal = {};
BatteryGauge s_gauge       = BATTERY_GAUGE_INITIALIZER; // owned by the sensors task
int s_gauge_saved_pct      = -1;                        // what is stored, -1 if nothing
ChargerState s_charger_state = ChargerState::NoPower;   // guarded by s_lock
ChargerSupervisor s_supervisor;                         // owned by the sensors task
ChargerSilence s_charger_silence;                       // owned by the sensors task
uint16_t s_config_diff     = 0;                         // of the last configuration

// A time stamp of 0 means "never": avoid it for a reading taken at 0 ms.
uint32_t stamp(void)
{
  const uint32_t now = esp_log_timestamp();
  return (now != 0) ? now : 1;
}

void readSkin(void)
{
  float millivolts = 0.0f;
  bool saturated   = false;
  const bool ok    = skinProbeReadMillivolts(&millivolts, &saturated);
  // No answer from the ADC: no reading, and the chain is left as it was.
  const SkinResult r = ok ? s_skin.update(millivolts, saturated, s_skin_cal)
                          : SkinResult{false, SkinProbeReading::Open, 0.0f, 0.0f};

  xSemaphoreTake(s_lock, portMAX_DELAY);
  const SkinProbeReading before = s_snapshot.skin_reading;
  s_snapshot.skin_read_ok   = ok;
  s_snapshot.skin_reads++;
  if (!ok) {
    s_snapshot.skin_fails++;
  }
  s_snapshot.skin_saturated = ok && saturated;
  s_snapshot.skin_mv        = ok ? millivolts : 0.0f;
  if (ok) {
    s_snapshot.skin_reading = r.reading;
  }
  s_snapshot.skin_valid = r.valid;
  if (r.valid) {
    s_snapshot.skin_c          = r.celsius;
    s_snapshot.skin_filtered_c = r.filtered;
    s_snapshot.skin_ok_ms      = stamp();
  }
  xSemaphoreGive(s_lock);

  if (ok && r.reading != before) {
    // A short and an open circuit call for different repairs: probe or
    // connector damaged, against probe unplugged.
    if (r.reading == SkinProbeReading::Ok) {
      ESP_LOGI(TAG, "skin probe reading again");
    } else {
      ESP_LOGW(TAG, "skin probe %s (%.1f mV)",
               r.reading == SkinProbeReading::Short ? "SHORT CIRCUIT" : "OPEN CIRCUIT",
               static_cast<double>(millivolts));
    }
  }
}

void readRoom(void)
{
  RoomSensorReading reading = {};
  updateRoomSensor(&reading);

  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.air_valid = reading.temperature_valid;
  s_snapshot.air_reads++;
  if (!reading.temperature_valid) {
    s_snapshot.air_fails++;
  }
  if (reading.temperature_valid) {
    s_snapshot.air_c     = reading.temperature_c;
    s_snapshot.air_ok_ms = stamp();
  }
  if (reading.humidity_valid) {
    s_snapshot.humidity_pct   = reading.humidity_pct;
    s_snapshot.humidity_ok_ms = stamp();
  }
  if (reading.redundant_valid) {
    s_snapshot.air_redundant_c     = reading.redundant_c;
    s_snapshot.air_redundant_ok_ms = stamp();
  }
  xSemaphoreGive(s_lock);
}

// Every cycle (200 ms): voltage and current of the supply of the fan.
void readFanRail(void)
{
  float volts = 0.0f, amps = 0.0f;
  if (!boardReadRail(Rail::Fan, &volts, &amps)) {
    return;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.fan_v     = volts;
  s_snapshot.fan_a     = amps;
  s_snapshot.fan_ok_ms = stamp();
  s_snapshot.fan_samples++;
  xSemaphoreGive(s_lock);
}

// Once a second. The current firmware looks for the sensor on every reading
// while it is missing; this looks for it every ten, so it can be plugged in
// later, and with a measurement, not with the probe of the I2C driver: a
// probe of an empty address every second, on the bus of the skin probe and
// of the supply monitors, is what finding PRB-147 found behind readings that
// failed with nothing wrong on the bus. A failed reading publishes nothing
// (finding PRB-38: the current firmware publishes whatever was on the stack).
void readAmbient(void)
{
  constexpr uint8_t kFailsToMissing = 5;
  constexpr uint8_t kLookEvery      = 10;
  static bool present       = false;
  static uint8_t fails      = 0;
  static uint8_t since_look = kLookEvery; // the first reading looks
  if (!present) {
    if (++since_look < kLookEvery) {
      return;
    }
    since_look = 0;
  }
  float celsius = 0.0f, rh = 0.0f;
  if (!sht4xRead(I2cBus::Main, AMBIENT_SENSOR_I2C_ADDRESS, &celsius, &rh)) {
    if (present && ++fails >= kFailsToMissing) {
      present = false;
      ESP_LOGW(TAG, "ambient sensor (SHT4x) lost");
    }
    return;
  }
  if (!present) {
    present = true;
    ESP_LOGI(TAG, "ambient sensor (SHT4x) found");
  }
  fails = 0;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.ambient_c      = celsius;
  s_snapshot.ambient_rh_pct = rh;
  s_snapshot.ambient_ok_ms  = stamp();
  xSemaphoreGive(s_lock);
}

// Every cycle (200 ms): voltage of the system rail, for the undervoltage
// alarm, and its current, for the current ramp of the heater.
void readSystemRail(void)
{
  float volts = 0.0f, amps = 0.0f;
  if (!boardReadRail(Rail::System, &volts, &amps)) {
    return;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.system_v     = volts;
  s_snapshot.system_a     = amps;
  s_snapshot.system_ok_ms = stamp();
  s_snapshot.system_samples++;
  xSemaphoreGive(s_lock);
}

// Every cycle (200 ms): voltage and current of the phototherapy lamp. The
// current firmware reads it every 110 ms; its loop moves once a second.
void readLampRail(void)
{
  float volts = 0.0f, amps = 0.0f;
  if (!boardReadRail(Rail::Phototherapy, &volts, &amps)) {
    return;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.lamp_v     = volts;
  s_snapshot.lamp_a     = amps;
  s_snapshot.lamp_ok_ms = stamp();
  s_snapshot.lamp_samples++;
  xSemaphoreGive(s_lock);
}

// Every cycle (200 ms): voltage and current of the heater. A monitor that
// was there at start-up and stops answering is told to the alarm system,
// which also sees every failed reading: its alarm goes only after a while
// without any (finding PRB-41).
void readHeaterRail(void)
{
  static uint32_t fails = 0;
  float volts = 0.0f, amps = 0.0f;
  const bool ok = boardReadRail(Rail::Heater, &volts, &amps);
  bool lost_now = false;
  bool back_now = false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (ok) {
    fails                          = 0;
    back_now                       = s_snapshot.heater_monitor_lost;
    s_snapshot.heater_monitor_lost = false;
    s_snapshot.heater_v            = volts;
    s_snapshot.heater_a            = amps;
    s_snapshot.heater_ok_ms        = stamp();
    s_snapshot.heater_samples++;
  } else if (s_snapshot.heater_monitor_present) {
    s_snapshot.heater_monitor_fails++;
    if (!s_snapshot.heater_monitor_lost && ++fails >= kHeaterMonitorFailsToLost) {
      s_snapshot.heater_monitor_lost = true;
      lost_now                       = true;
    }
  }
  xSemaphoreGive(s_lock);
  if (lost_now) {
    ESP_LOGE(TAG, "HEATER CURRENT MONITOR LOST (%u readings failed in a row)",
             static_cast<unsigned>(kHeaterMonitorFailsToLost));
  }
  if (back_now) {
    ESP_LOGW(TAG, "heater current monitor answers again");
  }
}

// --- charger (block B5) ---------------------------------------------------------

// The writes of the supervisor, done by the driver, with what they did in the
// log. Every line here is one event, never one a second: the supervisor
// limits the attempts that repeat.
class DriverPort : public ChargerPort {
 public:
  bool configure() override
  {
    ChargerConfigReport r = {};
    const bool ok         = bq25730Configure(&r);
    s_config_diff         = r.differing;
    ChargerRegisterWrite w[kChargerConfigWrites];
    chargerConfigV19(w);
    if (!r.answered) {
      ESP_LOGE(TAG, "charger: no answer to its identification");
      return false;
    }
    if (r.manufacturer != BQ25730_MFR_ID_EXPECTED || r.device != BQ25730_DEV_ID_EXPECTED) {
      ESP_LOGW(TAG, "charger: identification 0x%02X/0x%02X, not the 0x%02X/0x%02X of a BQ25730",
               r.manufacturer, r.device, BQ25730_MFR_ID_EXPECTED, BQ25730_DEV_ID_EXPECTED);
    }
    for (size_t i = 0; i < r.written; i++) {
      if (r.differing & (1u << i)) {
        ESP_LOGW(TAG, "charger: %s written 0x%04X, reads back 0x%04X", w[i].name, w[i].value,
                 r.readback[i]);
      }
    }
    if (r.failed_at >= 0) {
      ESP_LOGE(TAG, "charger: %s did not answer (%u of %u registers written)",
               w[r.failed_at].name, static_cast<unsigned>(r.written),
               static_cast<unsigned>(kChargerConfigWrites));
    } else if (r.fatal) {
      ESP_LOGE(TAG, "charger: THE CONVERTER FREQUENCY READS BACK WRONG (ChargeOption0 0x%04X): "
                    "not configured",
               r.readback[0]);
    } else {
      const uint16_t opt0 = r.readback[0];
      ESP_LOGI(TAG, "charger: ChargeOption0 0x%04X (%s kHz, low power %s), input limit %u mA, "
                    "VINDPM %u mV, charge %u mA at %u mV",
               opt0, (opt0 & kChargeOption0Pwm400kHz) ? "400" : "800",
               (opt0 & kChargeOption0LowPower) ? "ON" : "off", kChargerIinLimitMa, kChargerVindpmMv,
               kChargerChargeMa, kChargerAbsorptionMv);
    }
    return ok;
  }
  bool setChargeInhibit(bool inhibit) override { return bq25730SetChargeInhibit(inhibit); }
  // ChargerPort promises false on a value read back that is not the one
  // written (a failed read back gives 0xFFFF): the supervisor must not take a
  // charge voltage that did not stick for float, which would also report the
  // battery full. Only the bits of the field are compared (charger_config.cpp).
  // The supervisor tries again every reading and logs its failure at a limited
  // rate: here a wrong value is logged once, until it changes.
  bool setChargeCurrent(uint16_t ma) override
  {
    constexpr uint16_t kField = 0x1FC0;
    uint16_t back = 0;
    const bool ok = bq25730SetChargeCurrent(ma, &back);
    const bool same = ((back ^ chargerChargeCurrentReg(ma)) & kField) == 0;
    static uint16_t told = 0;
    if (ok && !same && back != told) {
      told = back;
      ESP_LOGW(TAG, "charger: charge current written 0x%04X, reads back 0x%04X",
               chargerChargeCurrentReg(ma), back);
    }
    return ok && same;
  }
  bool setChargeVoltage(uint16_t mv) override
  {
    constexpr uint16_t kField = 0x7FF0;
    uint16_t back = 0;
    const bool ok = bq25730SetChargeVoltage(mv, &back);
    const bool same = ((back ^ chargerChargeVoltageReg(mv)) & kField) == 0;
    static uint16_t told = 0;
    if (ok && !same && back != told) {
      told = back;
      ESP_LOGW(TAG, "charger: charge voltage written 0x%04X, reads back 0x%04X",
               chargerChargeVoltageReg(mv), back);
    }
    return ok && same;
  }
};

DriverPort s_port;

void sayChargerEvents(uint16_t events, const ChargerMeasurements &m)
{
  if (events & kChargerConfigured) {
    ESP_LOGI(TAG, "charger configured");
  }
  if (events & kChargerConfigFailed) {
    ESP_LOGE(TAG, "CHARGER NOT CONFIGURED: tried again with a growing wait (5 s to 5 min); "
                  "until then the battery does not charge");
  }
  if (events & kChargerMainsBack) {
    ESP_LOGI(TAG, "adapter detected: charger configured again, absorption");
  }
  if (events & kChargerMainsBackFailed) {
    ESP_LOGE(TAG, "ADAPTER DETECTED AND THE CHARGER COULD NOT BE CONFIGURED: tried again at "
                  "every reading");
  }
  const ChargerSupervisorStatus st = s_supervisor.status();
  if (events & kChargerPolicyApplied) {
    ESP_LOGW(TAG, "charge policy: %s (VBAT %u mV)", charge_policy_name(st.policy_applied),
             m.vbat_mv);
  }
  if (events & kChargerPolicyFailed) {
    ESP_LOGE(TAG, "charge policy: %s COULD NOT BE APPLIED (VBAT %u mV); tried again",
             charge_policy_name(st.policy_wanted), m.vbat_mv);
  }
  if (events & kChargerFloatEntered) {
    ESP_LOGI(TAG, "absorption over (charge below %u mA for %u s): float at %u mV", kChargerTermMa,
             static_cast<unsigned>(kChargerTermHoldMs / 1000u), kChargerFloatMv);
  }
  if (events & kChargerFloatFailed) {
    ESP_LOGE(TAG, "THE FLOAT VOLTAGE COULD NOT BE WRITTEN: the battery stays at the absorption "
                  "voltage; tried again");
  }
}

// The last percentage of the gauge, back from the NVS. Once, before the first
// sample.
void restoreGauge(void)
{
  NvsKvStore kv;
  uint8_t pct = 255;
  if (kv.getU8(kBatteryNamespace, kBatteryKeySoc, &pct) == KvStatus::Ok && pct <= 100) {
    s_gauge_saved_pct = pct;
    battery_gauge_restore(&s_gauge, pct);
    ESP_LOGI(TAG, "battery gauge: %u %% stored", static_cast<unsigned>(pct));
  } else {
    ESP_LOGI(TAG, "battery gauge: nothing stored");
  }
}

void persistGauge(void)
{
  if (!batteryPersistDue(s_gauge_saved_pct, s_gauge)) {
    return;
  }
  NvsKvStore kv;
  if (kv.setU8(kBatteryNamespace, kBatteryKeySoc, s_gauge.percent) == KvStatus::Ok) {
    s_gauge_saved_pct = s_gauge.percent;
    ESP_LOGI(TAG, "stored: battery gauge at %u %%", static_cast<unsigned>(s_gauge.percent));
  } else {
    // Not said again until the percentage moves: s_gauge_saved_pct follows
    // it so that a store that keeps failing is tried once every 5 points.
    s_gauge_saved_pct = s_gauge.percent;
    ESP_LOGE(TAG, "THE BATTERY GAUGE COULD NOT BE STORED");
  }
}

// In every cycle (200 ms, MAINS_DETECTOR_SAMPLE_PERIOD_MS): one reading of the
// mains for the detector of the alarm, which lives with the other alarm
// checks (alarm_detectors.h).
//
// The bit of the charger counts whenever the chip answers. The current
// firmware also asks for the charger to be configured; here a charger that
// answers and could not be configured still says whether it sees its input.
//
// The fault of the charger (alarm 24) has three causes: the charger has not
// answered for 30 s (charger_silence.h, PRB-148), the watch of the mains is
// blind, or the configuration at the return of the mains fails. The first one
// is the common case: the CHRG_OK pin goes on giving a reading of the mains
// when the charger is silent, so the watch is not blind then.
void sampleMains(void)
{
  uint16_t status        = 0;
  const bool reg_valid   = bq25730ReadChargerStatus(&status);
  const bool reg_present = reg_valid && (status & BQ25730_STAT_AC_STAT) != 0;
  const bool silent      = s_charger_silence.update(reg_valid);
  const uint32_t now     = stamp();
  const bool pin_usable  = mains_pin_usable(true, now, bq25730LastWriteMs());
  const bool pin         = mainsPresentPin();
  const MainsReading r   = mains_reading_combine(reg_valid, reg_present, pin_usable, pin);

  static bool was_fault = false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.mains_valid       = r.valid;
  s_snapshot.mains_present     = r.present;
  s_snapshot.mains_reg_valid   = reg_valid;
  s_snapshot.mains_reg_present = reg_present;
  s_snapshot.mains_pin_usable  = pin_usable;
  s_snapshot.mains_pin         = pin;
  s_snapshot.mains_samples++;
  if (r.valid) {
    s_snapshot.mains_valid_ms = now;
  }
  // mains_detector_blind() of the current firmware, on the same time stamp.
  const bool blind = static_cast<uint32_t>(now - s_snapshot.mains_valid_ms) > MAINS_DETECTOR_BLIND_MS;
  const bool fault = silent || blind || s_supervisor.reconfigFailing();
  s_snapshot.charger_comm_fault = fault;
  xSemaphoreGive(s_lock);

  if (fault != was_fault) {
    was_fault = fault;
    if (fault) {
      ESP_LOGE(TAG, "CHARGER FAULT: %s; the battery may not be charging and the watch of the "
                    "mains may be blind (limit %u s)",
               silent  ? "the charger does not answer"
               : blind ? "no valid reading of the mains"
                       : "its configuration at the return of the mains fails",
               static_cast<unsigned>(MAINS_DETECTOR_BLIND_MS / 1000u));
    } else {
      ESP_LOGI(TAG, "charger fault over");
    }
  }
}

// Once a second, as CHARGER_STATUS_PERIOD_MS of the current firmware: the
// complete reading, what the supervisor writes after it, and the gauge.
void readCharger(void)
{
  static uint32_t last_ms     = 0;
  static bool last_failed     = false;
  static bool gauge_restored  = false;
  ChargerRegisters regs       = {};
  const bool ok               = bq25730ReadRegisters(&regs);
  const uint32_t now          = stamp();
  const uint32_t dt_ms        = (last_ms != 0) ? (now - last_ms) : 0;
  last_ms                     = now;
  const ChargerMeasurements m = chargerDecode(regs);

  sayChargerEvents(s_supervisor.onReading(s_port, ok, m, now), m);

  // Without mains the battery current is the one of the system rail of the
  // board: the IDCHG of the charger read 0 with 6.7 A leaving the battery on
  // the bench (note of battery_gauge.h). With mains, IDCHG.
  uint16_t dischg_ma = m.idchg_ma;
  if (ok && !m.ac_present) {
    float volts = 0.0f, amps = 0.0f;
    dischg_ma = (boardReadRail(Rail::System, &volts, &amps) && amps > 0.0f && amps < 60.0f)
                    ? static_cast<uint16_t>(amps * 1000.0f)
                    : 0;
  }
  if (!gauge_restored) {
    gauge_restored = true;
    restoreGauge();
  }
  // "Full" is the float of the supervisor, after its step of this reading.
  battery_gauge_sample(&s_gauge, ok, m.ac_present, s_supervisor.inFloat(), m.vbat_mv, dischg_ma,
                       m.ichg_ma, dt_ms);
  persistGauge();
  const uint32_t report = battery_gauge_pack(&s_gauge);

  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (ok) {
    s_snapshot.charger       = m;
    s_snapshot.charger_ok_ms = now;
  }
  s_snapshot.charger_sup         = s_supervisor.status();
  s_snapshot.charger_config_diff = s_config_diff;
  s_snapshot.stack_free          = static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr));
  s_snapshot.battery_state       = static_cast<uint8_t>(s_gauge.state);
  s_snapshot.battery_level       = s_gauge.level;
  s_snapshot.battery_pct         = s_gauge.percent;
  s_snapshot.battery_known       = s_gauge.known;
  s_snapshot.battery_report      = report;
  s_snapshot.battery_low         = battery_gauge_report_low(report);
  const ChargerState before      = s_charger_state;
  s_charger_state                = ok ? m.state : before;
  xSemaphoreGive(s_lock);

  if (ok != !last_failed) {
    if (ok) {
      ESP_LOGI(TAG, "charger answering");
    } else {
      ESP_LOGE(TAG, "charger not answering");
    }
    last_failed = !ok;
  }
  static bool logged = false;
  if (ok && (m.state != before || !logged)) {
    logged = true;
    ESP_LOGI(TAG, "charger %s: VBUS %u mV, VBAT %u mV, VSYS %u mV, IIN %u mA, ICHG %u mA, "
                  "IDCHG %u mA (status 0x%04X)",
             chargerStateName(m.state), m.vbus_mv, m.vbat_mv, m.vsys_mv, m.iin_ma, m.ichg_ma,
             m.idchg_ma, m.status);
  }
}

void sensorsTask(void *)
{
  // The configuration of the charger (block B5): one attempt now, and the
  // loop below tries again if it fails. Here and not in sensorsStart(): every
  // write to the charger is made by this task.
  const uint16_t began = s_supervisor.begin(s_port, stamp());
  sayChargerEvents(began, ChargerMeasurements{});

  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.started_ms          = stamp();
  s_snapshot.charger_sup         = s_supervisor.status();
  s_snapshot.charger_config_diff = s_config_diff;
  xSemaphoreGive(s_lock);

  TickType_t wake = xTaskGetTickCount();
  for (int cycle = 0;; cycle = (cycle + 1) % kRoomEvery) {
    readSkin();
    readFanRail();
    readSystemRail();
    readHeaterRail();
    readLampRail();
    if (s_room_present && cycle == 0) {
      readRoom();
    }
    // The charger, in the order of the current firmware: the retries of a
    // configuration that failed, the mains for the alarm, and once a second
    // the complete reading. A V19 always carries the charger: one that does
    // not answer is a fault, not a board without it.
    {
      const uint16_t events = s_supervisor.poll(s_port, stamp());
      if (events != 0) {
        sayChargerEvents(events, ChargerMeasurements{});
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_snapshot.charger_sup         = s_supervisor.status();
        s_snapshot.charger_config_diff = s_config_diff;
        xSemaphoreGive(s_lock);
      }
    }
    sampleMains();
    if (cycle == 0) {
      readCharger();
    }
    if (cycle == 0) {
      readAmbient();
    }
    vTaskDelayUntil(&wake, kPeriod);
  }
}

} // namespace

void sensorsStart(const DeviceSettings &settings)
{
  if (s_lock != nullptr) {
    return;
  }
  s_skin_cal = SkinCalibration{settings.rawSkinLow, settings.rawSkinRange, settings.referenceRange,
                               settings.referenceLow, settings.fineTuneSkin};
  s_snapshot.skin_reading    = SkinProbeReading::Ok;
  s_snapshot.skin_calibrated = (settings.rawSkinRange != 0.0f);
  ESP_LOGI(TAG, "skin probe: %s, fine tuning %+.2f C",
           s_snapshot.skin_calibrated ? "two-point calibration applied" : "no calibration stored",
           static_cast<double>(settings.fineTuneSkin));
  float volts = 0.0f, amps = 0.0f;
  s_snapshot.system_monitor_present = boardReadRail(Rail::System, &volts, &amps);
  s_snapshot.heater_monitor_present = boardReadRail(Rail::Heater, &volts, &amps);
  if (!s_snapshot.heater_monitor_present) {
    ESP_LOGE(TAG, "heater current monitor not answering: the heater cannot be tested");
  }
  s_lock = xSemaphoreCreateMutex();
  // The bus is looked for only here. Looking again later would take the pads
  // of J14 away from the USB port every time, on a board that has no air
  // sensor on I2C. With the bus found, a sensor that did not answer now is
  // looked for again while reading (room_sensor.cpp, finding PRB-127).
  s_room_present = initRoomSensor();
#ifdef CONFIG_INCUNEST_DC_BENCH_NET
  // Bench aid: what answers on each bus, noted here, with both buses
  // installed and nothing reading them yet (finding PRB-147).
  boardStateScanBuses();
#endif

  if (s_lock == nullptr ||
      xTaskCreate(sensorsTask, "sensors", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "sensors task not started");
  }
}

SensorsSnapshot sensorsSnapshot(void)
{
  SensorsSnapshot copy = {};
  if (s_lock != nullptr) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    // No stamp is handed out old enough to look new again when the 32-bit
    // clock wraps (finding PRB-134): the control and the alarms judge a reading
    // by the age of its stamp, and one that stopped 49.7 days ago passed for
    // fresh for some seconds. Here, and not where the readings are taken, so
    // that it also holds with the sensors task stopped.
    const uint32_t now      = esp_log_timestamp();
    uint32_t *const stamps[] = {
        &s_snapshot.skin_ok_ms,   &s_snapshot.air_ok_ms,     &s_snapshot.humidity_ok_ms,
        &s_snapshot.air_redundant_ok_ms, &s_snapshot.fan_ok_ms, &s_snapshot.ambient_ok_ms,
        &s_snapshot.system_ok_ms, &s_snapshot.heater_ok_ms,  &s_snapshot.lamp_ok_ms,
        &s_snapshot.charger_ok_ms};
    for (uint32_t *stamp : stamps) {
      *stamp = alarmStampKeptPast(*stamp, now);
    }
    copy = s_snapshot;
    xSemaphoreGive(s_lock);
  }
  return copy;
}

bool sensorReadingFresh(uint32_t ok_ms)
{
  return ok_ms != 0 && alarmStampAgeMs(ok_ms, esp_log_timestamp()) <= PROTO_TEL_SENSOR_STALE_MS;
}
