#pragma once
/*
 * Family notice ("hold my hand") from ThingsBoard, pure part (E1.3 step 4),
 * as family_tb.h and family_state.cpp of the current firmware: the shared
 * attributes hand_hold_until (epoch in ms) and family_qr_url, asked for on
 * each connection and followed live. The notice itself (deadline, URL,
 * CTRL,FAMILY) is family_notice of incunest_dc_logic.
 */
#include <stddef.h>
#include <stdint.h>

#include "modules/family/family_notice.h"

inline constexpr char kTbFamilyKeysRequest[] = "{\"sharedKeys\":\"hand_hold_until,family_qr_url\"}";
// Ids of the family request, apart from those of the firmware request: the
// answer to each request is the whole picture of ITS keys only.
inline constexpr uint32_t kTbFamilyRequestBase = 1000000000u;

struct TbFamilyAttrs {
  bool has_hold;
  double until_ms;
  FamilyUrlAction url_action;
  char url[FAMILY_URL_MAX + 1]; // for FAMILY_URL_SET; "" if the text was too long
};

// json: a live update of v1/devices/me/attributes (from_request false) or the
// answer to our request, {"shared":{...}} (true). In the answer an absent key
// was deleted in ThingsBoard. A live {"deleted":[...]} that names
// family_qr_url clears it. false: not JSON, or nothing about the notice.
bool tbParseFamily(const char *json, bool from_request, TbFamilyAttrs *out);

// "v1/devices/me/attributes/request/<kTbFamilyRequestBase + n>".
size_t tbFamilyRequestTopic(uint32_t n, char *out, size_t len);

// The topic is the answer to a family request.
bool tbIsFamilyResponse(const char *topic, size_t len);
