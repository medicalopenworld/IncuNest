#include "system/stored_settings.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace {

const char *TAG = "CFG";

// Namespace and keys of Firmware/motherBoard/include/config/preferences_keys.h
constexpr char NS_CFG[]     = "mb_cfg";
constexpr char KEY_LANG[]   = "lang";
constexpr char KEY_SERIAL[] = "serial";

constexpr uint8_t kDefaultLanguage = 1;

} // namespace

StoredSettings storedSettingsLoad(void)
{
  StoredSettings settings = {0, kDefaultLanguage};

  // The NVS holds the settings of the unit: never erased from here.
  esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "NVS not available: %s", esp_err_to_name(err));
    return settings;
  }
  nvs_handle_t nvs = 0;
  err              = nvs_open(NS_CFG, NVS_READONLY, &nvs);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "no stored settings (%s): defaults", esp_err_to_name(err));
    return settings;
  }
  nvs_get_i32(nvs, KEY_SERIAL, &settings.serialNumber); // left as it is if missing
  nvs_get_u8(nvs, KEY_LANG, &settings.language);
  nvs_close(nvs);
  ESP_LOGI(TAG, "serial number %ld, language %u", static_cast<long>(settings.serialNumber),
           static_cast<unsigned>(settings.language));
  return settings;
}
