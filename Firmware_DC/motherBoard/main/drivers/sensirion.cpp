#include "drivers/sensirion.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/board.h"

namespace {

// CRC-8 of Sensirion: polynomial 0x31, initial value 0xFF, over two bytes.
uint8_t crc8(const uint8_t *data)
{
  uint8_t crc = 0xFF;
  for (int i = 0; i < 2; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x31) : static_cast<uint8_t>(crc << 1);
    }
  }
  return crc;
}

SensirionFault s_fault = {};

bool command(I2cBus bus, uint8_t address, uint16_t code, SensirionStep step = SensirionStep::Command)
{
  const uint8_t out[2] = {static_cast<uint8_t>(code >> 8), static_cast<uint8_t>(code)};
  const esp_err_t err  = i2cBusWrite(bus, address, out, sizeof(out));
  if (err != ESP_OK) {
    s_fault = {step, err, {}};
  }
  return err == ESP_OK;
}

// Reads `words` 16-bit values, each followed by its CRC.
bool readWords(I2cBus bus, uint8_t address, uint16_t *values, int words)
{
  uint8_t in[6] = {};
  const esp_err_t err = (words > 2) ? ESP_ERR_INVALID_ARG
                                    : i2cBusRead(bus, address, in, static_cast<size_t>(words) * 3);
  if (err != ESP_OK) {
    s_fault = {SensirionStep::Read, err, {}};
    return false;
  }
  for (int i = 0; i < words; i++) {
    if (crc8(&in[i * 3]) != in[i * 3 + 2]) {
      s_fault = {SensirionStep::Crc, 0, {in[0], in[1], in[2], in[3], in[4], in[5]}};
      return false;
    }
    values[i] = static_cast<uint16_t>((in[i * 3] << 8) | in[i * 3 + 1]);
  }
  return true;
}

constexpr uint16_t kSts3xSingleShotHigh = 0x2400; // no clock stretching
constexpr TickType_t kSts3xMeasure      = pdMS_TO_TICKS(16); // 15.5 ms at most

constexpr uint16_t kShtc3Wake      = 0x3517;
constexpr uint16_t kShtc3Sleep     = 0xB098;
constexpr uint16_t kShtc3ReadId    = 0xEFC8;
constexpr uint16_t kShtc3Measure   = 0x7866; // temperature first, normal mode, no clock stretching
constexpr uint16_t kShtc3IdMask    = 0x083F;
constexpr uint16_t kShtc3IdValue   = 0x0807;
constexpr TickType_t kShtc3WakeUp  = pdMS_TO_TICKS(1);  // 240 us at most
constexpr TickType_t kShtc3Convert = pdMS_TO_TICKS(13); // 12.1 ms at most

} // namespace

SensirionFault sensirionLastFault(void) { return s_fault; }

bool sht4xRead(I2cBus bus, uint8_t address, float *celsius, float *humidity_pct)
{
  constexpr uint8_t kMeasureHigh     = 0xFD;              // high repeatability, no heater
  constexpr TickType_t kMeasureDelay = pdMS_TO_TICKS(10); // 8.3 ms at most
  uint16_t raw[2] = {0, 0};
  if (i2cBusWrite(bus, address, &kMeasureHigh, 1) != ESP_OK) {
    return false;
  }
  vTaskDelay(kMeasureDelay + 1);
  if (!readWords(bus, address, raw, 2)) {
    return false;
  }
  *celsius = -45.0f + 175.0f * static_cast<float>(raw[0]) / 65535.0f;
  float rh = -6.0f + 125.0f * static_cast<float>(raw[1]) / 65535.0f;
  *humidity_pct = (rh < 0.0f) ? 0.0f : (rh > 100.0f ? 100.0f : rh);
  return true;
}

bool sts3xRead(I2cBus bus, uint8_t address, float *celsius)
{
  uint16_t raw = 0;
  if (!command(bus, address, kSts3xSingleShotHigh)) {
    return false;
  }
  vTaskDelay(kSts3xMeasure + 1);
  if (!readWords(bus, address, &raw, 1)) {
    return false;
  }
  *celsius = -45.0f + 175.0f * static_cast<float>(raw) / 65535.0f;
  return true;
}

bool shtc3Detect(I2cBus bus)
{
  uint16_t id = 0;
  if (!command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3Wake)) {
    return false;
  }
  vTaskDelay(kShtc3WakeUp + 1);
  const bool ok = command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3ReadId) &&
                  readWords(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, &id, 1) &&
                  (id & kShtc3IdMask) == kShtc3IdValue;
  command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3Sleep);
  return ok;
}

bool shtc3Read(I2cBus bus, float *celsius, float *humidity_pct)
{
  uint16_t raw[2] = {0, 0};
  if (!command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3Wake, SensirionStep::Wake)) {
    return false;
  }
  vTaskDelay(kShtc3WakeUp + 1);
  bool ok = command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3Measure);
  if (ok) {
    vTaskDelay(kShtc3Convert + 1);
    ok = readWords(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, raw, 2);
  }
  command(bus, ROOM_SENSOR_SHTC3_I2C_ADDRESS, kShtc3Sleep);
  if (!ok) {
    return false;
  }
  *celsius      = -45.0f + 175.0f * static_cast<float>(raw[0]) / 65536.0f;
  *humidity_pct = 100.0f * static_cast<float>(raw[1]) / 65536.0f;
  return true;
}
