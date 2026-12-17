#include "drivers/gt911.h"

#include "esp_log.h"

#include "config/display_config.h"
#include "system/i2c_bus.h"

namespace {

const char *TAG = "GT911";

constexpr uint16_t kRegProductId = 0x8140; // 4 ASCII characters, "911"
constexpr uint16_t kRegPointInfo = 0x814E; // bit 7: new report; bits 3..0: touches
constexpr uint16_t kRegPoint1    = 0x814F; // id, x low, x high, y low, y high, size low, size high

uint8_t s_address    = 0;
Gt911Point s_last    = {false, 0, 0}; // what the filter reports
int s_no_finger      = 0;             // consecutive reads without finger while pressed
uint32_t s_fail_run  = 0;
Gt911Stats s_stats   = {};

bool readRegister(uint16_t reg, uint8_t *data, size_t len)
{
  const uint8_t out[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg)};
  return i2cBusWriteRead(s_address, out, sizeof(out), data, len) == ESP_OK;
}

bool writeRegister(uint16_t reg, uint8_t value)
{
  const uint8_t out[3] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg), value};
  return i2cBusWrite(s_address, out, sizeof(out)) == ESP_OK;
}

// A read with a finger on the screen.
void finger(const Gt911Point &point)
{
  if (!s_last.touched) {
    s_stats.press_events++;
  } else if (s_no_finger > 0) {
    // The finger never left: the reads without it were glitches.
    s_stats.release_glitches++;
  }
  s_no_finger    = 0;
  s_last         = point;
  s_stats.last_x = point.x;
  s_stats.last_y = point.y;
}

// A read without finger, or a failed read: the press ends only after
// kGt911ReleaseReads of them in a row; until then the last point stays.
void no_finger()
{
  if (!s_last.touched) {
    return;
  }
  if (++s_no_finger >= kGt911ReleaseReads) {
    s_no_finger = 0;
    s_last      = {false, 0, 0};
  }
}

void failed()
{
  s_stats.read_failures++;
  if (++s_fail_run > s_stats.max_fail_streak) {
    s_stats.max_fail_streak = s_fail_run;
  }
  no_finger();
}

} // namespace

bool gt911Init(void)
{
  const uint8_t candidates[] = {DISPLAY_I2C_ADDR_TOUCH, DISPLAY_I2C_ADDR_TOUCH_ALT};
  for (const uint8_t address : candidates) {
    s_address     = address;
    uint8_t id[4] = {0, 0, 0, 0};
    if (i2cBusProbe(address) && readRegister(kRegProductId, id, sizeof(id)) && id[0] == '9') {
      ESP_LOGI(TAG, "touch controller %c%c%c at 0x%02X", id[0], id[1], id[2], address);
      return true;
    }
  }
  s_address = 0;
  ESP_LOGE(TAG, "touch controller not found");
  return false;
}

bool gt911Read(Gt911Point *out)
{
  if (s_address == 0) {
    *out = {false, 0, 0};
    return false;
  }
  uint8_t info = 0;
  if (!readRegister(kRegPointInfo, &info, 1)) {
    failed();
    *out = s_last;
    return false;
  }
  if ((info & 0x80) == 0) {
    // No new report since the last read: the finger has not moved or lifted.
    s_fail_run = 0;
    *out       = s_last;
    return true;
  }
  const uint8_t touches = info & 0x0F;
  if (touches > 0) {
    uint8_t data[7] = {};
    if (!readRegister(kRegPoint1, data, sizeof(data))) {
      failed();
      *out = s_last;
      return false;
    }
    Gt911Point point = {true, static_cast<uint16_t>(data[1] | (data[2] << 8)),
                        static_cast<uint16_t>(data[3] | (data[4] << 8))};
    finger(point);
  } else {
    no_finger();
  }
  s_fail_run = 0;
  // The controller keeps the report until it is acknowledged.
  writeRegister(kRegPointInfo, 0);

  *out = s_last;
  return true;
}

Gt911Stats gt911Stats(void)
{
  return s_stats;
}
