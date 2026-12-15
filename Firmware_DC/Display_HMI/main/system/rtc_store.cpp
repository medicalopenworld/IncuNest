#include "system/rtc_store.h"

#include "nvs.h"
#include "nvs_flash.h"

namespace {

// Namespace and key of Firmware/Display_HMI/include/config/EEPROM_defines.h
constexpr char NS_CFG[]     = "hmi_cfg";
constexpr char KEY_RTC_TZ[] = "rtc_tz";

} // namespace

RtcStoredTz rtcStoreLoad(void)
{
  RtcStoredTz stored = {0, TZ_SOURCE_NONE, PROTO_TIME_SOURCE_NONE};
  // The NVS holds the settings of the unit: never erased from here.
  if (nvs_flash_init() != ESP_OK) {
    return stored;
  }
  nvs_handle_t nvs = 0;
  if (nvs_open(NS_CFG, NVS_READONLY, &nvs) != ESP_OK) {
    return stored;
  }
  uint32_t word = 0;
  if (nvs_get_u32(nvs, KEY_RTC_TZ, &word) == ESP_OK) {
    rtcStoreUnpack(word, &stored);
  }
  nvs_close(nvs);
  return stored;
}
