#include "system/rtc_store.h"

#include "nvs.h"
#include "nvs_flash.h"

namespace {

// Namespace and key of Firmware/Display_HMI/include/config/EEPROM_defines.h
constexpr char NS_CFG[]     = "hmi_cfg";
constexpr char KEY_RTC_TZ[] = "rtc_tz";

// Offset to unsigned so that the quarters fit in a byte.
constexpr int kTzBias = 48;
// "Something is written here": without it UTC-12 with unknown sources would
// pack as 0 and look like an empty NVS.
constexpr uint32_t kMagic = 1u << 16;

} // namespace

bool rtcStoreUnpack(uint32_t word, RtcStoredTz *out)
{
  if (out == nullptr) {
    return false;
  }
  out->tzQuarters = 0;
  out->tzSource   = TZ_SOURCE_NONE;
  out->src        = PROTO_TIME_SOURCE_NONE;
  if ((word & kMagic) == 0) {
    return false;
  }
  const int quarters    = static_cast<int>(word & 0xFFu) - kTzBias;
  const unsigned source = (word >> 8) & 0x0Fu;
  const unsigned rank   = (word >> 12) & 0x0Fu;
  if (quarters < PROTO_TZ_QUARTERS_MIN || quarters > PROTO_TZ_QUARTERS_MAX ||
      source > TZ_SOURCE_MANUAL || rank > PROTO_TIME_SOURCE_MANUAL) {
    return false;
  }
  out->tzQuarters = static_cast<int8_t>(quarters);
  out->tzSource   = static_cast<uint8_t>(source);
  out->src        = static_cast<Proto_TimeSource>(rank);
  return true;
}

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
