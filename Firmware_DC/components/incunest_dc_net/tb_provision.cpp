#include "tb_provision.h"

#include <stdio.h>
#include <string.h>

namespace {

// Appends s to out as the body of a JSON string. false if it does not fit.
bool appendJsonString(char *out, size_t len, size_t *pos, const char *s)
{
  for (const char *p = s; *p != '\0'; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    char esc[7];
    const char *chunk = esc;
    size_t n          = 0;
    if (c == '"' || c == '\\') {
      esc[0] = '\\';
      esc[1] = static_cast<char>(c);
      n      = 2;
    } else if (c < 0x20) {
      n = static_cast<size_t>(snprintf(esc, sizeof(esc), "\\u%04x", c));
    } else {
      esc[0] = static_cast<char>(c);
      n      = 1;
    }
    if (*pos + n >= len) {
      return false;
    }
    memcpy(out + *pos, chunk, n);
    *pos += n;
  }
  out[*pos] = '\0';
  return true;
}

bool appendRaw(char *out, size_t len, size_t *pos, const char *s)
{
  const size_t n = strlen(s);
  if (*pos + n >= len) {
    return false;
  }
  memcpy(out + *pos, s, n + 1);
  *pos += n;
  return true;
}

const char *skipSpace(const char *p)
{
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  return p;
}

// The value after "key": in json (the first occurrence), or nullptr. Enough
// for the answers of ThingsBoard: flat objects with unique keys, and one
// nested object for MQTT_BASIC, searched on its own.
const char *valueOf(const char *json, const char *key)
{
  char pattern[40];
  const int n = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(pattern)) {
    return nullptr;
  }
  const char *p = strstr(json, pattern);
  if (p == nullptr) {
    return nullptr;
  }
  p = skipSpace(p + n);
  if (*p != ':') {
    return nullptr;
  }
  return skipSpace(p + 1);
}

// Copies the JSON string at p (which must start with a quote) to out.
// Escapes are refused: no token or status of ThingsBoard has them.
bool readString(const char *p, char *out, size_t len)
{
  if (p == nullptr || *p != '"') {
    return false;
  }
  ++p;
  size_t n = 0;
  while (*p != '"') {
    if (*p == '\0' || *p == '\\' || n + 1 >= len) {
      return false;
    }
    out[n++] = *p++;
  }
  out[n] = '\0';
  return true;
}

} // namespace

size_t tbDeviceName(int32_t serial, unsigned retry, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  const int n = (retry == 0) ? snprintf(out, len, "IncuNest-%ld", static_cast<long>(serial))
                             : snprintf(out, len, "IncuNest-%ld_%u", static_cast<long>(serial), retry);
  if (n <= 0 || static_cast<size_t>(n) >= len) {
    out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(n);
}

size_t tbProvisionRequest(const char *device_name, const char *key, const char *secret, char *out,
                          size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  out[0] = '\0';
  if (device_name == nullptr || key == nullptr || secret == nullptr || device_name[0] == '\0' ||
      key[0] == '\0' || secret[0] == '\0') {
    return 0;
  }
  size_t pos = 0;
  const bool ok = appendRaw(out, len, &pos, "{\"deviceName\":\"") &&
                  appendJsonString(out, len, &pos, device_name) &&
                  appendRaw(out, len, &pos, "\",\"provisionDeviceKey\":\"") &&
                  appendJsonString(out, len, &pos, key) &&
                  appendRaw(out, len, &pos, "\",\"provisionDeviceSecret\":\"") &&
                  appendJsonString(out, len, &pos, secret) && appendRaw(out, len, &pos, "\"}");
  if (!ok) {
    memset(out, 0, len); // the secret is not left half written
    return 0;
  }
  return pos;
}

const char *tbProvisionAnswerName(TbProvisionAnswer a)
{
  switch (a) {
  case TbProvisionAnswer::Token:
    return "token";
  case TbProvisionAnswer::Refused:
    return "refused";
  case TbProvisionAnswer::Unexpected:
    return "unexpected credentials type";
  case TbProvisionAnswer::Malformed:
  default:
    return "malformed";
  }
}

TbProvisionAnswer tbParseProvisionResponse(const char *json, char token[kTbTokenMax + 1])
{
  if (token != nullptr) {
    token[0] = '\0';
  }
  if (json == nullptr || token == nullptr) {
    return TbProvisionAnswer::Malformed;
  }
  char status[16];
  if (!readString(valueOf(json, "status"), status, sizeof(status))) {
    return TbProvisionAnswer::Malformed;
  }
  if (strcmp(status, "SUCCESS") != 0) {
    return TbProvisionAnswer::Refused;
  }
  char type[24];
  if (!readString(valueOf(json, "credentialsType"), type, sizeof(type))) {
    return TbProvisionAnswer::Malformed;
  }
  const char *value = valueOf(json, "credentialsValue");
  bool ok           = false;
  if (strcmp(type, "ACCESS_TOKEN") == 0) {
    ok = readString(value, token, kTbTokenMax + 1);
  } else if (strcmp(type, "MQTT_BASIC") == 0) {
    // As the current firmware: the user name is kept as the token.
    if (value == nullptr || *value != '{') {
      return TbProvisionAnswer::Malformed;
    }
    ok = readString(valueOf(value, "userName"), token, kTbTokenMax + 1);
  } else {
    return TbProvisionAnswer::Unexpected;
  }
  if (!ok || token[0] == '\0') {
    memset(token, 0, kTbTokenMax + 1);
    return TbProvisionAnswer::Malformed;
  }
  return TbProvisionAnswer::Token;
}

bool TbProvisionPolicy::due(uint32_t now_ms) const
{
  if (registered_ || exhausted_) {
    return false;
  }
  return !in_flight_ || static_cast<uint32_t>(now_ms - sent_ms_) >= kAnswerTimeoutMs;
}

void TbProvisionPolicy::sent(uint32_t now_ms)
{
  in_flight_ = true;
  sent_ms_   = now_ms;
}

void TbProvisionPolicy::answer(TbProvisionAnswer a)
{
  if (!in_flight_) {
    return; // an answer nobody asked for
  }
  switch (a) {
  case TbProvisionAnswer::Token:
    in_flight_  = false;
    registered_ = true;
    break;
  case TbProvisionAnswer::Refused:
    in_flight_ = false;
    if (retry_ < kTbProvisionMaxRetries) {
      ++retry_; // the next name
    } else {
      exhausted_ = true;
    }
    break;
  case TbProvisionAnswer::Unexpected:
  case TbProvisionAnswer::Malformed:
  default:
    // The current firmware stays waiting for ever here. The same name is
    // asked again once the answer time is over.
    break;
  }
}
