#include "disp_settings.h"

#include "control_types.h" // NUM_LANGUAGES

DispHumEnBoot dispHumEnOnBoot(bool forced, bool has_key, uint8_t stored)
{
  if (!forced) {
    return {1, true};
  }
  return {has_key ? static_cast<uint8_t>(stored != 0) : kDispHumEnDefault, false};
}

DispSettingsLoad dispSettingsLoad(KvStore &kv)
{
  DispSettingsLoad out = {{kDispLangDefault, kDispHumEnDefault != 0, kDispSvcEnDefault != 0}, 0, 0};
  const auto write = [&](const char *key, uint8_t v) {
    out.writes++;
    if (kv.setU8(kDispNsCfg, key, v) != KvStatus::Ok) {
      out.write_errors++;
    }
  };

  // lang. Missing: written once, so that the current display, should it come
  // back, does not take the NVS for an empty one and erase it.
  uint8_t v = 0;
  if (!kv.hasKey(kDispNsCfg, kDispKeyLang)) {
    write(kDispKeyLang, kDispLangDefault);
  } else if (kv.getU8(kDispNsCfg, kDispKeyLang, &v) == KvStatus::Ok && v < NUM_LANGUAGES) {
    out.settings.language = v;
  }

  // hum_en, with the policy of the current display.
  uint8_t mark          = 0;
  const bool forced     = kv.getU8(kDispNsCfg, kDispKeyHumEnForced, &mark) == KvStatus::Ok && mark != 0;
  uint8_t stored        = 0;
  const bool has_key    = kv.getU8(kDispNsCfg, kDispKeyHumEn, &stored) == KvStatus::Ok;
  const DispHumEnBoot h = dispHumEnOnBoot(forced, has_key, stored);
  out.settings.humidity_enabled = h.value != 0;
  if (h.write) {
    write(kDispKeyHumEn, h.value);
    write(kDispKeyHumEnForced, 1);
  }

  // svc_en: on unless stored as 0.
  if (kv.getU8(kDispNsCfg, kDispKeySvcEn, &v) == KvStatus::Ok) {
    out.settings.service_reminder = v != 0;
  }
  return out;
}

KvStatus dispSettingsStore(KvStore &kv, DispSettingKey key, uint8_t value)
{
  switch (key) {
  case DispSettingKey::Language:
    if (value >= NUM_LANGUAGES) {
      return KvStatus::Error;
    }
    return kv.setU8(kDispNsCfg, kDispKeyLang, value);
  case DispSettingKey::HumidityEnabled:
    return kv.setU8(kDispNsCfg, kDispKeyHumEn, value != 0 ? 1 : 0);
  case DispSettingKey::ServiceReminder:
    return kv.setU8(kDispNsCfg, kDispKeySvcEn, value != 0 ? 1 : 0);
  }
  return KvStatus::Error;
}

bool dispHumidityPanelVisible(bool enabled, bool state_known, bool humidity_on)
{
  return enabled || (state_known && humidity_on);
}

DispHumEnChange dispHumEnChangeAllowed(bool want_enabled, bool state_live, bool humidity_on)
{
  if (want_enabled) {
    return DispHumEnChange::Ok;
  }
  if (!state_live) {
    return DispHumEnChange::NoState;
  }
  return humidity_on ? DispHumEnChange::HumidityRunning : DispHumEnChange::Ok;
}
