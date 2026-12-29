#include "system/stored_settings.h"

#include <cinttypes>
#include <cstdio>

#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs_kv_store.h"

namespace {

const char *TAG = "CFG";

DeviceSettings s_settings;
SettingsLoadReport s_report;
int s_writes = 0;

void logReport(const DeviceSettings &s, const SettingsLoadReport &r, int writes)
{
  if (r.firstBoot) {
    ESP_LOGW(TAG, "first boot of this unit: %s, serial %s, %d NVS writes",
             r.migrated ? "legacy EEPROM layout migrated" : "defaults written",
             r.serialRestored ? "kept" : "none", writes);
  } else {
    ESP_LOGI(TAG, "settings read, %d NVS writes", writes);
  }
  ESP_LOGI(TAG, "serial %" PRId32 ", language %u, mode %u, setpoint %.2f C, humidity %u %%",
           s.serialNumber, static_cast<unsigned>(s.language), static_cast<unsigned>(s.controlMode),
           static_cast<double>(s.desiredControlTemperature),
           static_cast<unsigned>(s.desiredControlHumidity));
  ESP_LOGI(TAG, "cutouts: air %.1f C, skin %.1f C; heater max %.2f A; fan pwm %" PRId32
                "/%" PRId32 ", pid %u, tach %u",
           static_cast<double>(s.airTemperatureSetMax), static_cast<double>(s.skinTemperatureSetMax),
           static_cast<double>(s.heaterMaxPowerAmps), s.fanCtlPwm, s.fanPwrSupplyPwm,
           static_cast<unsigned>(s.fanPidEnabled), static_cast<unsigned>(s.fanHasSpeedFeedback));
  if (r.storeUnreadable) {
    ESP_LOGE(TAG, "THE STORE COULD NOT BE READ: nothing erased, nothing written; what could not be "
                  "read runs on its default");
  }
  if (r.corrected != 0) {
    ESP_LOGW(TAG, "values replaced or clamped on read: mask 0x%04" PRIx32, r.corrected);
  }
  // Warnings of the current firmware, kept as warnings: they matter on a
  // bench capture.
  if (r.airCutoutBelowSetpointMax) {
    ESP_LOGW(TAG, "air thermal cutout %.1f C is below the maximum setpoint (%.1f C): a setpoint "
                  "above it would trip the cutout. Not migrated on purpose.",
             static_cast<double>(s.airTemperatureSetMax),
             static_cast<double>(settings_defaults::kAirSetpointMax));
  }
  if (r.skinCutoutRaised) {
    ESP_LOGW(TAG, "skin thermal cutout raised once from %.1f C to %.1f C (it was the highest skin "
                  "setpoint itself)",
             static_cast<double>(settings_defaults::kSkinCutoutLegacy),
             static_cast<double>(settings_defaults::kSkinCutout));
  }
  if (r.skinCutoutNotAboveSetpointMax) {
    ESP_LOGW(TAG, "skin thermal cutout %.1f C is not above the maximum skin setpoint (%.1f C): a "
                  "setpoint near it would trip the cutout. Kept as stored.",
             static_cast<double>(s.skinTemperatureSetMax),
             static_cast<double>(settings_defaults::kSkinSetpointMax));
  }
  if (s.calibrationError) {
    // Not a warning (finding PRB-36): no unit is calibrated one by one.
    ESP_LOGI(TAG, "no two-point calibration stored for the skin probe (cal_ref_rng = 0): read with "
                  "its nominal curve");
  }
  if (r.photoSeedDiscarded) {
    ESP_LOGW(TAG, "phototherapy PWM seed discarded: calibrated for another current target");
  }
  if (r.photoDroppedOnColdBoot) {
    ESP_LOGW(TAG, "cold boot: phototherapy not resumed");
  }
  // The humidity is stored and never resumed (the humidifier restarts only by
  // an order of the operator); the temperature and the phototherapy are.
  ESP_LOGW(TAG, "restoreState=%d actuation=%u -> resumes temperature=%d; humidity=%d is stored "
                "and not resumed; resumes photo=%d (timer %" PRId32 " min)",
           r.restoreState ? 1 : 0, static_cast<unsigned>(s.actuation), s.temperatureControl ? 1 : 0,
           s.humidityControl ? 1 : 0, s.phototherapy ? 1 : 0, s.restorePhotoMinutes);
}

} // namespace

const DeviceSettings &storedSettingsLoad(void)
{
  // The NVS holds the settings of the unit: never erased from here.
  const esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) {
    // Defaults in memory, nothing written: the unit keeps whatever it has.
    ESP_LOGE(TAG, "NVS not available (%s): defaults, nothing stored", esp_err_to_name(err));
  }

  const esp_reset_reason_t reason = esp_reset_reason();
  const bool restore = settingsRestoreAfterReset(reason == ESP_RST_POWERON, reason == ESP_RST_BROWNOUT);
  ESP_LOGW(TAG, "reset reason %d, restoreState=%d", static_cast<int>(reason), restore ? 1 : 0);

  NvsKvStore kv;
  if (err == ESP_OK) {
    s_report = settingsLoad(kv, restore, &s_settings);
  } else {
    // Same reads on an empty store, without the first-boot writes.
    struct EmptyStore : KvStore {
      bool hasKey(const char *, const char *) override { return true; }
      KvStatus getU8(const char *, const char *, uint8_t *) override { return KvStatus::Missing; }
      KvStatus getU16(const char *, const char *, uint16_t *) override { return KvStatus::Missing; }
      KvStatus getI32(const char *, const char *, int32_t *) override { return KvStatus::Missing; }
      KvStatus getU32(const char *, const char *, uint32_t *) override { return KvStatus::Missing; }
      KvStatus getBlob(const char *, const char *, void *, size_t *) override { return KvStatus::Missing; }
      KvStatus setU8(const char *, const char *, uint8_t) override { return KvStatus::Error; }
      KvStatus setU16(const char *, const char *, uint16_t) override { return KvStatus::Error; }
      KvStatus setI32(const char *, const char *, int32_t) override { return KvStatus::Error; }
      KvStatus setU32(const char *, const char *, uint32_t) override { return KvStatus::Error; }
      KvStatus setBlob(const char *, const char *, const void *, size_t) override { return KvStatus::Error; }
      KvStatus setStr(const char *, const char *, const char *) override { return KvStatus::Error; }
      KvStatus eraseKey(const char *, const char *) override { return KvStatus::Error; }
      KvStatus eraseNamespace(const char *) override { return KvStatus::Error; }
    } empty;
    s_report = settingsLoad(empty, restore, &s_settings);
  }
  s_writes = kv.writes();
  logReport(s_settings, s_report, s_writes);
  return s_settings;
}

const DeviceSettings &storedSettings(void)
{
  return s_settings;
}

const SettingsLoadReport &storedSettingsReport(void)
{
  return s_report;
}

size_t storedSettingsJson(char *buf, size_t len)
{
  const DeviceSettings &s     = s_settings;
  const SettingsLoadReport &r = s_report;
  const int n = snprintf(
      buf, len,
      "{\"serial\":%" PRId32 ",\"lang\":%u,\"mode\":%u,\"ctrl_temp\":%.2f,\"ctrl_hum\":%u,"
      "\"air_t_max\":%.2f,\"skin_t_max\":%.2f,\"heat_max_a\":%.2f,\"fan_ctl_pwm\":%" PRId32
      ",\"fan_pwr_pwm\":%" PRId32 ",\"fan_pid_en\":%u,\"fan_rpm_fb\":%u,"
      "\"cal\":{\"sk_low\":%.3f,\"sk_rng\":%.3f,\"ref_rng\":%.3f,\"ref_low\":%.3f,\"ft_skin\":%.3f,"
      "\"ft_air\":%.3f,\"error\":%s},"
      "\"rt\":{\"standby\":%.2f,\"ctrl\":%.2f,\"heater\":%.2f,\"fan\":%.2f,\"photo\":%.2f,\"hum\":%.2f},"
      "\"periods\":[%" PRId32 ",%" PRId32 ",%" PRId32 "],"
      "\"state\":{\"actuation\":%u,\"photo\":%s,\"photo_seed\":%u,\"photo_min\":%" PRId32
      ",\"restore_temp\":%s,\"restore_hum\":%s},"
      "\"report\":{\"first_boot\":%s,\"migrated\":%s,\"restore\":%s,\"corrected\":%" PRIu32
      ",\"air_cutout_low\":%s,\"skin_cutout_raised\":%s,\"skin_cutout_low\":%s"
      ",\"nvs_writes\":%d}}",
      s.serialNumber, static_cast<unsigned>(s.language), static_cast<unsigned>(s.controlMode),
      static_cast<double>(s.desiredControlTemperature), static_cast<unsigned>(s.desiredControlHumidity),
      static_cast<double>(s.airTemperatureSetMax), static_cast<double>(s.skinTemperatureSetMax),
      static_cast<double>(s.heaterMaxPowerAmps), s.fanCtlPwm, s.fanPwrSupplyPwm,
      static_cast<unsigned>(s.fanPidEnabled), static_cast<unsigned>(s.fanHasSpeedFeedback),
      static_cast<double>(s.rawSkinLow), static_cast<double>(s.rawSkinRange),
      static_cast<double>(s.referenceRange), static_cast<double>(s.referenceLow),
      static_cast<double>(s.fineTuneSkin), static_cast<double>(s.fineTuneAir),
      s.calibrationError ? "true" : "false", static_cast<double>(s.standbyTime),
      static_cast<double>(s.controlActiveTime), static_cast<double>(s.heaterActiveTime),
      static_cast<double>(s.fanActiveTime), static_cast<double>(s.phototherapyActiveTime),
      static_cast<double>(s.humidifierActiveTime), s.actuatingPeriod, s.phototherapyPeriod,
      s.standbyPeriod, static_cast<unsigned>(s.actuation), s.phototherapy ? "true" : "false",
      static_cast<unsigned>(s.phototherapyIntensity), s.restorePhotoMinutes,
      s.temperatureControl ? "true" : "false", s.humidityControl ? "true" : "false",
      r.firstBoot ? "true" : "false", r.migrated ? "true" : "false",
      r.restoreState ? "true" : "false", r.corrected,
      r.airCutoutBelowSetpointMax ? "true" : "false", r.skinCutoutRaised ? "true" : "false",
      r.skinCutoutNotAboveSetpointMax ? "true" : "false", s_writes);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
