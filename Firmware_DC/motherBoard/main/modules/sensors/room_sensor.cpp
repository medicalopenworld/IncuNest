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
// STS35 addresses is normally empty: asking it costs one command that nobody
// acknowledges.
//
// A sensor is looked for with a measurement, not with the probe of the I2C
// driver (finding PRB-147): after a probe of an empty address the reading that
// followed it failed now and then, and on some starts every reading failed
// until the next probe, ten readings later: enough for the alarm of the air
// sensor. A measurement also proves more: the CRC of what was read.
constexpr int kLookAgainEvery = 10;
int s_readings_since_look     = 0;

// A run of failed readings leaves in the log why its first one failed and
// how long it lasted (finding PRB-147): until 2026-12-30 a reading failed
// without a word.
uint32_t s_failed_in_a_row = 0;
uint32_t s_reading_no      = 0;

const char *stepName(SensirionStep step)
{
  switch (step) {
  case SensirionStep::Wake:    return "wake-up";
  case SensirionStep::Command: return "command";
  case SensirionStep::Read:    return "read";
  case SensirionStep::Crc:     return "CRC";
  default:                     return "none";
  }
}

void noteResult(bool valid, bool shtc3_answered, float shtc3_c, bool second_try)
{
  if (!second_try) {
    s_reading_no++;
  }
  // The first ones and then one in a hundred: a bus that needs it in every
  // reading must not fill the log.
  static uint32_t s_second_tries = 0;
  if (valid && second_try && (s_second_tries++ < 5 || s_second_tries % 100 == 0)) {
    const SensirionFault f = sensirionLastFault();
    ESP_LOGW(TAG, "air reading %u needed a second try after a reset of the bus (step %s, error 0x%x; %d since the last look for sensors; %u so far)",
             static_cast<unsigned>(s_reading_no), stepName(f.step), static_cast<unsigned>(f.err),
             s_readings_since_look, static_cast<unsigned>(s_second_tries));
  }
  if (!valid && !second_try) {
    return; // the second try decides
  }
  if (valid) {
    if (s_failed_in_a_row > 0) {
      ESP_LOGW(TAG, "air reading back after %u failed (reading %u, %d since the last look for sensors)",
               static_cast<unsigned>(s_failed_in_a_row), static_cast<unsigned>(s_reading_no),
               s_readings_since_look);
    }
    s_failed_in_a_row = 0;
    return;
  }
  if (s_failed_in_a_row++ == 0) {
    const SensirionFault f = sensirionLastFault();
    if (shtc3_answered) {
      ESP_LOGW(TAG, "air reading FAILED (reading %u, %d since the last look for sensors): out of range, %.1f C",
               static_cast<unsigned>(s_reading_no), s_readings_since_look, static_cast<double>(shtc3_c));
    } else {
      ESP_LOGW(TAG,
               "air reading FAILED (reading %u, %d since the last look for sensors): step %s, error 0x%x, "
               "bytes %02X %02X %02X %02X %02X %02X",
               static_cast<unsigned>(s_reading_no), s_readings_since_look, stepName(f.step),
               static_cast<unsigned>(f.err), f.raw[0], f.raw[1], f.raw[2], f.raw[3], f.raw[4], f.raw[5]);
    }
  }
}

bool stsAnswers(uint8_t address)
{
  float celsius = 0.0f;
  return sts3xRead(I2cBus::AirSensor, address, &celsius);
}

void lookAgainForMissing(void)
{
  for (int i = 0; i < kStsCount; i++) {
    if (!s_sts_present[i] && stsAnswers(kStsAddresses[i])) {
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
      s_sts_present[i] = stsAnswers(kStsAddresses[i]);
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

namespace {

// One reading of every sensor present.
bool readOnce(RoomSensorReading *out, bool second_try)
{
  *out = {};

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
  const bool shtc3_answered = s_shtc3_present && shtc3Read(I2cBus::AirSensor, &shtc3_c, &shtc3_pct);
  const bool shtc3_ok       = shtc3_answered && inRange(shtc3_c);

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
  noteResult(out->temperature_valid, shtc3_answered, shtc3_c, second_try);
  return out->temperature_valid;
}

} // namespace

bool updateRoomSensor(RoomSensorReading *out)
{
  if (++s_readings_since_look >= kLookAgainEvery) {
    s_readings_since_look = 0;
    lookAgainForMissing();
  }
  if (readOnce(out, false)) {
    return true;
  }
  // A failed reading is tried once more after a reset of the bus (finding
  // PRB-147): the I2C driver can be left answering "failed" to transfers the
  // sensor would take, and a sensor cut short in the middle of a read holds
  // the data line. Only when a reading has failed.
  i2cBusRecover(I2cBus::AirSensor);
  return readOnce(out, true);
}
