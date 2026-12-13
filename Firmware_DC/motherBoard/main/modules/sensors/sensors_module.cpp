#include "modules/sensors/sensors_module.h"

#include <cmath>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "config/board.h"
#include "drivers/bq25730.h"
#include "drivers/sensirion.h"
#include "system/i2c_bus.h"
#include "modules/control/battery_gauge.h"
#include "modules/sensors/room_sensor.h"
#include "protocol.h"
#include "system/board_sensors.h"

namespace {

const char *TAG = "SENS";

constexpr TickType_t kPeriod      = pdMS_TO_TICKS(200); // skin probe: 5 readings a second
constexpr int kRoomEvery          = 5;                  // air sensor: one a second
constexpr uint32_t kStackBytes    = 4096;
constexpr UBaseType_t kPriority   = 4;

SemaphoreHandle_t s_lock = nullptr;
SensorsSnapshot s_snapshot = {};
bool s_room_present        = false;
SkinChain s_skin;            // owned by the sensors task
SkinCalibration s_skin_cal = {};
bool s_charger_present     = false;
BatteryGauge s_gauge       = BATTERY_GAUGE_INITIALIZER; // owned by the sensors task
ChargerState s_charger_state = ChargerState::NoPower;   // guarded by s_lock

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
// while it is missing; so does this, so it can be plugged in later. A failed
// reading publishes nothing (finding H-38: the current firmware publishes
// whatever was on the stack).
void readAmbient(void)
{
  static bool present = false;
  static uint8_t fails = 0;
  constexpr uint8_t kFailsToMissing = 5;
  if (!present) {
    if (!i2cBusProbe(I2cBus::Main, AMBIENT_SENSOR_I2C_ADDRESS)) {
      return;
    }
    present = true;
    fails   = 0;
    ESP_LOGI(TAG, "ambient sensor (SHT4x) found");
  }
  float celsius = 0.0f, rh = 0.0f;
  if (!sht4xRead(I2cBus::Main, AMBIENT_SENSOR_I2C_ADDRESS, &celsius, &rh)) {
    if (++fails >= kFailsToMissing) {
      present = false;
      ESP_LOGW(TAG, "ambient sensor (SHT4x) lost");
    }
    return;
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
// was there at start-up and stops answering is told to the alarm system.
void readHeaterRail(void)
{
  static uint32_t fails = 0;
  float volts = 0.0f, amps = 0.0f;
  const bool ok = boardReadRail(Rail::Heater, &volts, &amps);
  bool lost_now = false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (ok) {
    fails                     = 0;
    s_snapshot.heater_v       = volts;
    s_snapshot.heater_a       = amps;
    s_snapshot.heater_ok_ms   = stamp();
    s_snapshot.heater_samples++;
  } else if (s_snapshot.heater_monitor_present && !s_snapshot.heater_monitor_lost &&
             ++fails >= kHeaterMonitorFailsToLost) {
    s_snapshot.heater_monitor_lost = true;
    lost_now                       = true;
  }
  xSemaphoreGive(s_lock);
  if (lost_now) {
    ESP_LOGE(TAG, "HEATER CURRENT MONITOR LOST (%u readings failed in a row)",
             static_cast<unsigned>(kHeaterMonitorFailsToLost));
  }
}

// Once a second, as CHARGER_STATUS_PERIOD_MS of the current firmware.
void readCharger(void)
{
  static uint32_t last_ms     = 0;
  static bool last_failed     = false;
  ChargerRegisters regs       = {};
  const bool ok               = bq25730ReadRegisters(&regs);
  const uint32_t now          = stamp();
  const uint32_t dt_ms        = (last_ms != 0) ? (now - last_ms) : 0;
  last_ms                     = now;
  const ChargerMeasurements m = chargerDecode(regs);

  // Without mains the battery current is the one of the system rail of the
  // board: the IDCHG of the charger read 0 with 6.7 A leaving the battery on
  // the bench (note of battery_gauge.h). With mains, IDCHG.
  uint16_t dischg_ma = m.idchg_ma;
  if (ok && !m.ac_present) {
    float volts = 0.0f, amps = 0.0f;
    dischg_ma = (boardReadRail(Rail::System, &volts, &amps) && amps > 0.0f)
                    ? static_cast<uint16_t>(amps * 1000.0f)
                    : 0;
  }
  battery_gauge_sample(&s_gauge, ok, m.ac_present, m.state == ChargerState::Float, m.vbat_mv,
                       dischg_ma, m.ichg_ma, dt_ms);

  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (ok) {
    s_snapshot.charger       = m;
    s_snapshot.charger_ok_ms = now;
  }
  s_snapshot.battery_state = static_cast<uint8_t>(s_gauge.state);
  s_snapshot.battery_level = s_gauge.level;
  s_snapshot.battery_pct   = s_gauge.percent;
  s_snapshot.battery_known = s_gauge.known;
  const ChargerState before = s_charger_state;
  s_charger_state           = ok ? m.state : before;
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
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.started_ms = stamp();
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
    if (s_charger_present && cycle == 0) {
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
  // Looked for only here. Looking again later would take the pads of J14 away
  // from the USB port every time, on a board that has no air sensor on I2C.
  s_room_present = initRoomSensor();

  bool adc_written  = false;
  s_charger_present = bq25730EnsureAdc(&adc_written);
  if (!s_charger_present) {
    ESP_LOGE(TAG, "charger not answering: no battery readings");
  } else {
    ESP_LOGI(TAG, "charger ADC %s (ADCOption 0x%04X)",
             adc_written ? "turned on" : "already on", kChargerAdcOption);
  }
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
    copy = s_snapshot;
    xSemaphoreGive(s_lock);
  }
  return copy;
}

bool sensorReadingFresh(uint32_t ok_ms)
{
  return ok_ms != 0 && (esp_log_timestamp() - ok_ms) <= PROTO_TEL_SENSOR_STALE_MS;
}
