#include "tb_family.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr char kResponsePrefix[] = "v1/devices/me/attributes/response/";

bool namesUrl(JsonArrayConst deleted)
{
  for (JsonVariantConst v : deleted) {
    const char *k = v.as<const char *>();
    if (k != nullptr && strcmp(k, "family_qr_url") == 0) {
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
  StaticJsonDocument<768> doc;
  if (deserializeJson(doc, json) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
    return false;
  }
  JsonObjectConst root = doc.as<JsonObjectConst>();
  if (!from_request && root["deleted"].is<JsonArrayConst>()) {
    if (namesUrl(root["deleted"].as<JsonArrayConst>())) {
      out->url_action = FAMILY_URL_CLEAR;
      return true;
    }
    return false;
  }
  JsonObjectConst attrs = from_request ? root["shared"].as<JsonObjectConst>() : root;

  JsonVariantConst hold = attrs["hand_hold_until"];
  if (hold.is<double>()) {
    out->has_hold = true;
    out->until_ms = hold.as<double>();
  }
  JsonVariantConst url = attrs["family_qr_url"];
  const char *text     = url.is<const char *>() ? url.as<const char *>() : nullptr;
  out->url_action      = family_notice_url_action(attrs.containsKey("family_qr_url"),
                                                  text != nullptr, from_request);
  // Longer than the limit: empty, so no QR; never a cut prefix.
  if (out->url_action == FAMILY_URL_SET && strlen(text) <= FAMILY_URL_MAX) {
    snprintf(out->url, sizeof(out->url), "%s", text);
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
