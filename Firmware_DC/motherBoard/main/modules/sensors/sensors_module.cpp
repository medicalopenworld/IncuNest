#include "modules/sensors/sensors_module.h"

#include <cmath>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "modules/sensors/room_sensor.h"
#include "modules/sensors/skin_probe.h"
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
  const float celsius = (ok && !saturated) ? adcToCelsius(millivolts) : NAN;

  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_snapshot.skin_read_ok   = ok;
  s_snapshot.skin_saturated = ok && saturated;
  s_snapshot.skin_mv        = ok ? millivolts : 0.0f;
  if (!std::isnan(celsius)) {
    s_snapshot.skin_c     = celsius;
    s_snapshot.skin_ok_ms = stamp();
  }
  xSemaphoreGive(s_lock);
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

void sensorsStart(void)
{
  if (s_lock != nullptr) {
    return;
  }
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
