#include "system/board_sensors.h"

#include "driver/gpio.h"
#include "esp_log.h"

#include "config/board.h"
#include "drivers/ads1110.h"
#include "drivers/ina3221.h"

namespace {

const char *TAG = "SENS";

// Channel assignment of the V19 (Firmware/motherBoard/include/config/board.h).
constexpr Ina3221 kMainMonitor = {
    MAIN_DIGITAL_CURRENT_SENSOR_I2C_ADDRESS,
    {SYSTEM_SHUNT, PHOTOTHERAPY_SHUNT, FAN_SHUNT},
};
constexpr Ina3221 kSecondaryMonitor = {
    SECUNDARY_DIGITAL_CURRENT_SENSOR_I2C_ADDRESS,
    {HEATER_SHUNT, USB_SHUNT, 0}, // channel 3 is tied to ground on the V19
};

struct RailInput {
  const Ina3221 *monitor;
  unsigned channel;
};

RailInput inputOf(Rail rail)
{
  switch (rail) {
  case Rail::System:
    return {&kMainMonitor, 0};
  case Rail::Phototherapy:
    return {&kMainMonitor, 1};
  case Rail::Fan:
    return {&kMainMonitor, 2};
  case Rail::Heater:
    return {&kSecondaryMonitor, 0};
  case Rail::Usb:
  default:
    return {&kSecondaryMonitor, 1};
  }
}

} // namespace

bool boardSensorsInit(void)
{
  // The probe divider stays powered, as in the current firmware
  // (SKIN_NTC_PULSED_EXCITATION false). Powered here, well before the first
  // reading: a conversion taken 22 ms after powering it read 0 mV (bench V19,
  // 2026-12-11).
  gpio_set_level(BABY_TEMP_EN, 1);

  const bool main_ok      = ina3221Init(kMainMonitor);
  const bool secondary_ok = ina3221Init(kSecondaryMonitor);
  if (!main_ok) {
    ESP_LOGE(TAG, "INA3221 0x%02X (system, phototherapy, fan) not found", kMainMonitor.address);
  }
  if (!secondary_ok) {
    ESP_LOGE(TAG, "INA3221 0x%02X (heater, humidifier) not found", kSecondaryMonitor.address);
  }
  return main_ok && secondary_ok;
}

bool boardReadRail(Rail rail, float *volts, float *amps)
{
  const RailInput input = inputOf(rail);
  return ina3221BusVolts(*input.monitor, input.channel, volts) &&
         ina3221Amps(*input.monitor, input.channel, amps);
}

bool skinProbeReadMillivolts(float *millivolts, bool *saturated)
{
  return ads1110ReadSingleShot(ADS1110_I2C_ADDRESS, millivolts, saturated);
}
