#include "tb_family.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "modules/util/json_reader.h"

namespace {

constexpr char kResponsePrefix[] = "v1/devices/me/attributes/response/";

bool namesUrl(const JsonValue &deleted)
{
  for (JsonValue v = jsonFirst(deleted); v.exists(); v = jsonNext(deleted, v)) {
    if (jsonStringEquals(v, "family_qr_url")) {
      return true;
    }
  }
  return false;
}

} // namespace

bool tbParseFamily(const char *json, bool from_request, TbFamilyAttrs *out)
{
  if (json == nullptr || out == nullptr) {
    return false;
  }
  *out = TbFamilyAttrs{false, 0.0, FAMILY_URL_KEEP, ""};
  JsonValue root;
  if (!jsonParse(json, &root) || !root.is(JsonKind::Object)) {
    return false;
  }
  const JsonValue deleted = jsonMember(root, "deleted");
  if (!from_request && deleted.is(JsonKind::Array)) {
    if (namesUrl(deleted)) {
      out->url_action = FAMILY_URL_CLEAR;
      return true;
    }
    return false;
  }
  // In the answer the attributes come inside "shared"; without it (or with
  // something that is not an object there) there is no attribute at all.
  const JsonValue attrs = from_request ? jsonMember(root, "shared") : root;

  double until = 0.0;
  if (jsonNumber(jsonMember(attrs, "hand_hold_until"), &until)) {
    out->has_hold = true;
    out->until_ms = until;
  }
  const JsonValue url = jsonMember(attrs, "family_qr_url");
  out->url_action     = family_notice_url_action(url.exists(), url.is(JsonKind::String), from_request);
  // Longer than the limit: empty, so no QR; never a cut prefix. jsonString()
  // leaves the text empty when it does not fit.
  if (out->url_action == FAMILY_URL_SET) {
    jsonString(url, out->url, sizeof(out->url));
  }
  return out->has_hold || out->url_action != FAMILY_URL_KEEP;
}

size_t tbFamilyRequestTopic(uint32_t n, char *out, size_t len)
{
  const int w = snprintf(out, len, "v1/devices/me/attributes/request/%lu",
                         static_cast<unsigned long>(kTbFamilyRequestBase + n));
  return (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
}

bool tbIsFamilyResponse(const char *topic, size_t len)
{
  const size_t p = sizeof(kResponsePrefix) - 1;
  if (topic == nullptr || len <= p || len - p > 10 || memcmp(topic, kResponsePrefix, p) != 0) {
    return false;
  }
  char id[11];
  memcpy(id, topic + p, len - p);
  id[len - p] = '\0';
  char *end             = nullptr;
  const unsigned long v = strtoul(id, &end, 10);
  return end != id && *end == '\0' && v >= kTbFamilyRequestBase;
}
