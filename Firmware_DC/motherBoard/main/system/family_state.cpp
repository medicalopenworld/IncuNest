#include "system/family_state.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "system/system_clock.h"

namespace {

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
FamilyNotice s_notice;
bool s_inited = false;

// With s_mux taken.
FamilyNotice *notice()
{
  if (!s_inited) {
    family_notice_init(&s_notice);
    s_inited = true;
  }
  return &s_notice;
}

} // namespace

void familyApply(const TbFamilyAttrs &attrs, bool from_request)
{
  // The clock is read outside the critical section.
  const uint32_t now_epoch    = systemClockNowEpoch();
  const Proto_TimeSource src  = systemClockSource();
  const bool from_network     = src == PROTO_TIME_SOURCE_NTP || src == PROTO_TIME_SOURCE_NITZ;
  const uint32_t now_ms       = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  FamilyNotice *f = notice();
  if (attrs.has_hold) {
    family_notice_on_hand_hold(f, attrs.until_ms, from_request, now_epoch, from_network, now_ms);
  }
  if (attrs.url_action != FAMILY_URL_KEEP) {
    family_notice_set_url(f, attrs.url_action == FAMILY_URL_SET ? attrs.url : nullptr);
  }
  portEXIT_CRITICAL(&s_mux);
}

void familyOnDischarge()
{
  portENTER_CRITICAL(&s_mux);
  family_notice_on_discharge(notice());
  portEXIT_CRITICAL(&s_mux);
}

bool familyTakeMsg(uint32_t now_ms, bool force, FamilyMsg *out)
{
  portENTER_CRITICAL(&s_mux);
  const bool r = family_notice_take_msg(notice(), now_ms, force, out);
  portEXIT_CRITICAL(&s_mux);
  return r;
}
