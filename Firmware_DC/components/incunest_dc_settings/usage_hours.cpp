#include "usage_hours.h"

#include "kv_float.h"
#include "settings_keys.h"

using namespace settings_keys;

namespace {

const char *const kKey[USAGE_COUNT] = {KEY_RT_STANDBY, KEY_RT_CTRL, KEY_RT_HEATER,
                                       KEY_RT_FAN,     KEY_RT_HUM,  KEY_RT_PHOTO};

float *field(DeviceSettings &s, uint8_t c)
{
  switch (c) {
  case USAGE_STANDBY:    return &s.standbyTime;
  case USAGE_CONTROL:    return &s.controlActiveTime;
  case USAGE_HEATER:     return &s.heaterActiveTime;
  case USAGE_FAN:        return &s.fanActiveTime;
  case USAGE_HUMIDIFIER: return &s.humidifierActiveTime;
  case USAGE_PHOTO:      return &s.phototherapyActiveTime;
  default:               return nullptr;
  }
}

const float *field(const DeviceSettings &s, uint8_t c)
{
  return field(const_cast<DeviceSettings &>(s), c);
}

constexpr float kMsPerHour = 3600.0f * 1000.0f;

// Saturating: a counter that is never written (a store that always fails)
// stops growing instead of wrapping after 49 days.
void add(uint32_t *pending, uint32_t ms)
{
  *pending = (*pending > UINT32_MAX - ms) ? UINT32_MAX : *pending + ms;
}

} // namespace

void UsageHours::count(const UsageInputs &in, uint32_t elapsed_ms)
{
  if (elapsed_ms == 0) {
    return;
  }
  const bool active = in.temperature || in.humidity || in.phototherapy;
  if (!active) {
    add(&pending_ms_[USAGE_STANDBY], elapsed_ms);
    return;
  }
  add(&pending_ms_[USAGE_CONTROL], elapsed_ms);
  // The fan is ordered on with any of the three, the phototherapy alone too
  // (unitOrdersFan() in the actuators module), and counts once. The current
  // firmware does not count it with the phototherapy alone (finding PRB-50).
  add(&pending_ms_[USAGE_FAN], elapsed_ms);
  if (in.temperature) {
    add(&pending_ms_[USAGE_HEATER], elapsed_ms);
  }
  if (in.humidity) {
    add(&pending_ms_[USAGE_HUMIDIFIER], elapsed_ms);
  }
  if (in.photo_exposure) {
    add(&pending_ms_[USAGE_PHOTO], elapsed_ms);
  }
}

bool UsageHours::save(KvStore &kv, DeviceSettings &s)
{
  bool ok = true;
  for (uint8_t c = 0; c < USAGE_COUNT; c++) {
    if (pending_ms_[c] == 0) {
      continue;
    }
    float *const counter = field(s, c);
    // Summed in double: a float near 10 000 h steps by about 4 s, fine for
    // 15 min at a time, but not for the sum itself done in float.
    const float updated = static_cast<float>(static_cast<double>(*counter) +
                                             static_cast<double>(pending_ms_[c]) / kMsPerHour);
    if (kvSetFloat(kv, NS_RT, kKey[c], updated) != KvStatus::Ok) {
      ok = false;
      continue;
    }
    *counter       = updated;
    pending_ms_[c] = 0;
  }
  return ok;
}

float UsageHours::hours(const DeviceSettings &s, UsageCounter c) const
{
  if (c >= USAGE_COUNT) {
    return 0.0f;
  }
  return static_cast<float>(static_cast<double>(*field(s, c)) +
                            static_cast<double>(pending_ms_[c]) / kMsPerHour);
}
