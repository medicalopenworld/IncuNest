#include "debug/board_state.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include "drivers/bq25730.h"
#include "modules/sensors/room_sensor.h"
#include "modules/sensors/skin_probe.h"
#include "system/board_sensors.h"
#include "system/i2c_bus.h"
#include "system/power_rails.h"

namespace {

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

void addRail(Writer &out, const char *name, Rail rail)
{
  float volts = 0.0f;
  float amps  = 0.0f;
  if (boardReadRail(rail, &volts, &amps)) {
    out.add(",\"%s\":{\"v\":%.3f,\"a\":%.3f}", name, static_cast<double>(volts),
            static_cast<double>(amps));
  } else {
    out.add(",\"%s\":null", name);
  }
}

// Adds ,"name":value with the given number of decimals; null if not a number.
void addNumber(Writer &out, const char *name, float value, int decimals)
{
  if (std::isnan(value)) {
    out.add(",\"%s\":null", name);
  } else {
    out.add(",\"%s\":%.*f", name, decimals, static_cast<double>(value));
  }
}

} // namespace

size_t boardStateJson(char *buf, size_t len)
{
  Writer out = {buf, len, 0};
  out.add(",\"board\":{\"mains_ok\":%d", mainsPresentPin() ? 1 : 0);

  uint8_t found[16];
  const size_t count = i2cBusScan(I2cBus::Main, found, sizeof(found));
  out.add(",\"i2c\":[");
  for (size_t i = 0; i < count; i++) {
    out.add((i == 0) ? "%u" : ",%u", static_cast<unsigned>(found[i]));
  }
  out.add("]");

  // Empty when J14 is left as USB port (no air sensor found at start-up).
  const size_t count_j14 = i2cBusScan(I2cBus::AirSensor, found, sizeof(found));
  out.add(",\"i2c_j14\":[");
  for (size_t i = 0; i < count_j14; i++) {
    out.add((i == 0) ? "%u" : ",%u", static_cast<unsigned>(found[i]));
  }
  out.add("]");

  addRail(out, "system", Rail::System);
  addRail(out, "heater", Rail::Heater);
  addRail(out, "fan", Rail::Fan);
  addRail(out, "phototherapy", Rail::Phototherapy);
  addRail(out, "usb", Rail::Usb);

  float skin_mv  = 0.0f;
  bool saturated = false;
  if (skinProbeReadMillivolts(&skin_mv, &saturated)) {
    // Not calibrated; NAN (printed as null) when out of range.
    const float ohms    = adcToResistance(skin_mv);
    const float celsius = saturated ? NAN : adcToCelsius(skin_mv);
    out.add(",\"skin\":{\"mv\":%.2f,\"saturated\":%s", static_cast<double>(skin_mv),
            saturated ? "true" : "false");
    addNumber(out, "ohm", ohms, 1);
    addNumber(out, "c_raw", celsius, 2);
    out.add("}");
  } else {
    out.add(",\"skin\":null");
  }

  RoomSensorReading air = {};
  if (updateRoomSensor(&air)) {
    out.add(",\"air\":{\"c\":%.2f", static_cast<double>(air.temperature_c));
    addNumber(out, "rh", air.humidity_valid ? air.humidity_pct : NAN, 1);
    addNumber(out, "c_redundant", air.redundant_valid ? air.redundant_c : NAN, 2);
    out.add("}");
  } else {
    out.add(",\"air\":null");
  }

  uint8_t manufacturer = 0;
  uint8_t device       = 0;
  uint16_t status      = 0;
  if (bq25730ReadIds(&manufacturer, &device) && bq25730ReadChargerStatus(&status)) {
    out.add(",\"charger\":{\"mfr\":%u,\"dev\":%u,\"status\":%u}", static_cast<unsigned>(manufacturer),
            static_cast<unsigned>(device), static_cast<unsigned>(status));
  } else {
    out.add(",\"charger\":null");
  }

  out.add("}");
  return (out.used < len) ? out.used : 0;
}
