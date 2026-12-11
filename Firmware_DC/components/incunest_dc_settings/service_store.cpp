#include "service_store.h"

#include "kv_float.h"
#include "modules/service/service_calc.h"
#include "settings_keys.h"

using namespace settings_keys;

namespace {

const char *const kBaseKey[SVC_COUNT]  = {KEY_SVC_BASE_HEATER, KEY_SVC_BASE_FAN, KEY_SVC_BASE_HUM,
                                          KEY_SVC_BASE_PHOTO};
const char *const kEpochKey[SVC_COUNT] = {KEY_SVC_EPOCH_HEATER, KEY_SVC_EPOCH_FAN,
                                          KEY_SVC_EPOCH_HUM, KEY_SVC_EPOCH_PHOTO};

// Lifetime hours of each actuator, in the order of ServiceActuator.
float lifeHours(const DeviceSettings &s, uint8_t id)
{
  switch (id) {
  case SVC_HEATER:
    return s.heaterActiveTime;
  case SVC_FAN:
    return s.fanActiveTime;
  case SVC_HUMIDIFIER:
    return s.humidifierActiveTime;
  case SVC_PHOTO:
    return s.phototherapyActiveTime;
  default:
    return 0.0f;
  }
}

} // namespace

void ServiceStore::load(KvStore &kv)
{
  for (uint8_t i = 0; i < SVC_COUNT; i++) {
    base_[i] = kvGetFloatOr(kv, NS_RT, kBaseKey[i], 0.0f);
  }
}

void ServiceStore::buildReport(const DeviceSettings &s, ServiceReport *out) const
{
  float life[SVC_COUNT];
  uint32_t threshold[SVC_COUNT];
  for (uint8_t i = 0; i < SVC_COUNT; i++) {
    life[i]      = lifeHours(s, i);
    threshold[i] = service_threshold_hours(i);
  }
  service_calc_report(life, base_, threshold, out);
}

bool ServiceStore::markDone(KvStore &kv, uint8_t id, const DeviceSettings &s, uint32_t epoch_utc)
{
  if (id >= SVC_COUNT) {
    return false;
  }
  const float life = lifeHours(s, id);
  const bool base_ok  = kvSetFloat(kv, NS_RT, kBaseKey[id], life) == KvStatus::Ok;
  const bool epoch_ok = kv.setU32(NS_RT, kEpochKey[id], epoch_utc) == KvStatus::Ok;
  if (!base_ok || !epoch_ok) {
    return false;
  }
  base_[id] = life;
  return true;
}
