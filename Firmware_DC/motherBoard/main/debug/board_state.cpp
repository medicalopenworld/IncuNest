#include "debug/board_state.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include "drivers/bq25730.h"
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

} // namespace

size_t boardStateJson(char *buf, size_t len)
{
  Writer out = {buf, len, 0};
  out.add(",\"board\":{\"mains_ok\":%d", mainsPresentPin() ? 1 : 0);

  uint8_t found[16];
  const size_t count = i2cMainScan(found, sizeof(found));
  out.add(",\"i2c\":[");
  for (size_t i = 0; i < count; i++) {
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
    out.add(",\"skin\":{\"mv\":%.2f,\"saturated\":%s}", static_cast<double>(skin_mv),
            saturated ? "true" : "false");
  } else {
    out.add(",\"skin\":null");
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
