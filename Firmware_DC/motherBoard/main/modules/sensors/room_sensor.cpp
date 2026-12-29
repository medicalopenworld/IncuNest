#include "modules/sensors/room_sensor.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/board.h"
#include "drivers/sensirion.h"
#include "system/i2c_bus.h"

namespace {

const char *TAG = "ROOM";

// Readings outside this range are taken as faulty, as in the current firmware.
constexpr float DIG_TEMP_TO_DISCARD_MIN = 5.0f;
constexpr float DIG_TEMP_TO_DISCARD_MAX = 60.0f;

constexpr uint8_t kStsAddresses[] = {ROOM_SENSOR_STS35_I2C_ADDRESS_MAIN,
                                     ROOM_SENSOR_STS35_I2C_ADDRESS_REDUNDANT};
constexpr int kStsCount = sizeof(kStsAddresses) / sizeof(kStsAddresses[0]);

// The sensors hang from the 5 V rail, which has just come up when they are
// looked for: a few attempts instead of the single one of the current firmware.
constexpr int kDetectAttempts       = 3;
constexpr TickType_t kDetectSpacing = pdMS_TO_TICKS(50);

bool s_sts_present[kStsCount] = {false, false};
bool s_shtc3_present          = false;

bool inRange(float celsius)
{
  return celsius > DIG_TEMP_TO_DISCARD_MIN && celsius < DIG_TEMP_TO_DISCARD_MAX;
}

// A sensor that did not answer at start-up is looked for again, every
// kLookAgainEvery readings (finding PRB-127). The current firmware looks again
// after every failed reading; here, until 2026-12-26, a sensor missed at
// start-up (a slow power-up, a bad contact) was never read in that run: an
// STS35 not seen left the air cut-out without its second sensor, and nobody
// was told. Only on a board that found at least one sensor on I2C: with none,
// J14 was given back to the USB port (see initRoomSensor()). One of the two
// STS35 addresses is normally empty: asking it costs one address byte.
constexpr int kLookAgainEvery = 10;
int s_readings_since_look     = 0;

void lookAgainForMissing(void)
{
  for (int i = 0; i < kStsCount; i++) {
    if (!s_sts_present[i] && i2cBusProbe(I2cBus::AirSensor, kStsAddresses[i])) {
      s_sts_present[i] = true;
      ESP_LOGW(TAG, "STS35 0x%02X answers now: it was not seen at start-up", kStsAddresses[i]);
    }
  }
  if (!s_shtc3_present && shtc3Detect(I2cBus::AirSensor)) {
    s_shtc3_present = true;
    ESP_LOGW(TAG, "SHTC3 answers now: it was not seen at start-up");
  }
}

} // namespace

bool initRoomSensor(void)
{
  const esp_err_t err = i2cBusInit(I2cBus::AirSensor);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C bus of J14 not available: %s", esp_err_to_name(err));
    return false;
  }
  bool found = false;
  for (int attempt = 0; attempt < kDetectAttempts && !found; attempt++) {
    if (attempt > 0) {
      vTaskDelay(kDetectSpacing);
    }
    for (int i = 0; i < kStsCount; i++) {
      s_sts_present[i] = i2cBusProbe(I2cBus::AirSensor, kStsAddresses[i]);
      found            = found || s_sts_present[i];
    }
    s_shtc3_present = shtc3Detect(I2cBus::AirSensor);
    found           = found || s_shtc3_present;
  }
  if (!found) {
    ESP_LOGW(TAG, "no air sensor on the I2C bus of J14: J14 left as USB port");
    i2cBusReleaseAirSensor();
    return false;
  }
  ESP_LOGI(TAG, "air sensor on J14 (I2C): STS35 0x%02X=%d 0x%02X=%d SHTC3=%d", kStsAddresses[0],
           s_sts_present[0] ? 1 : 0, kStsAddresses[1], s_sts_present[1] ? 1 : 0,
           s_shtc3_present ? 1 : 0);
  return true;
}

bool updateRoomSensor(RoomSensorReading *out)
{
  *out = {};

  if (++s_readings_since_look >= kLookAgainEvery) {
    s_readings_since_look = 0;
    lookAgainForMissing();
  }

  float sts_sum = 0.0f;
  int sts_valid = 0;
  for (int i = 0; i < kStsCount; i++) {
    float celsius = 0.0f;
    if (s_sts_present[i] && sts3xRead(I2cBus::AirSensor, kStsAddresses[i], &celsius) &&
        inRange(celsius)) {
      sts_sum += celsius;
      sts_valid++;
    }
  }

  float shtc3_c   = 0.0f;
  float shtc3_pct = 0.0f;
  const bool shtc3_ok = s_shtc3_present && shtc3Read(I2cBus::AirSensor, &shtc3_c, &shtc3_pct) &&
                        inRange(shtc3_c);

  // The SHTC3 is the only source of humidity.
  if (shtc3_ok) {
    out->humidity_valid = true;
    out->humidity_pct   = shtc3_pct;
  }
  // Main temperature: the STS35 if it reads; otherwise the SHTC3, and then
  // there is no redundant value.
  if (sts_valid > 0) {
    out->temperature_valid = true;
    out->temperature_c     = sts_sum / static_cast<float>(sts_valid);
    out->redundant_valid   = shtc3_ok;
    out->redundant_c       = shtc3_c;
  } else if (shtc3_ok) {
    out->temperature_valid = true;
    out->temperature_c     = shtc3_c;
  }
  return out->temperature_valid;
}
