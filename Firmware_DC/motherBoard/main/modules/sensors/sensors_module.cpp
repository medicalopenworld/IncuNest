#include "modules/sensors/sensors_module.h"

#include <cmath>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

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
  s_snapshot.skin_saturated = ok && saturated;
  s_snapshot.skin_mv        = ok ? millivolts : 0.0f;
  if (ok) {
    s_snapshot.skin_reading = r.reading;
  }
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

void sensorsTask(void *)
{
  TickType_t wake = xTaskGetTickCount();
  for (int cycle = 0;; cycle = (cycle + 1) % kRoomEvery) {
    readSkin();
    if (s_room_present && cycle == 0) {
      readRoom();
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
  s_lock = xSemaphoreCreateMutex();
  // Looked for only here. Looking again later would take the pads of J14 away
  // from the USB port every time, on a board that has no air sensor on I2C.
  s_room_present = initRoomSensor();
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
