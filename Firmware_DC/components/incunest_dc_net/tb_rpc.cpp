#include "tb_rpc.h"

#include "wifi_policy.h"

#include <stdio.h>
#include <string.h>

namespace {

const char *skipSpace(const char *p)
{
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  return p;
}

// The value after "key": in json (the first occurrence at any depth), or
// nullptr. ThingsBoard requests are small objects with unique keys.
const char *valueOf(const char *json, const char *key)
{
  char pattern[24];
  const int n = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(pattern)) {
    return nullptr;
  }
  const char *p = strstr(json, pattern);
  if (p == nullptr) {
    return nullptr;
  }
  p = skipSpace(p + n);
  return (*p == ':') ? skipSpace(p + 1) : nullptr;
}

// A JSON string at p, with the simple escapes (\" \\ \/); \uXXXX and the
// control escapes are refused. false if it does not fit in len.
bool readString(const char *p, char *out, size_t len)
{
  if (p == nullptr || *p != '"' || len == 0) {
    return false;
  }
  ++p;
  size_t n = 0;
  while (*p != '"') {
    char c = *p;
    if (c == '\0' || static_cast<unsigned char>(c) < 0x20) {
      return false;
    }
    if (c == '\\') {
      ++p;
      if (*p != '"' && *p != '\\' && *p != '/') {
        return false;
      }
      c = *p;
    }
    if (n + 1 >= len) {
      return false;
    }
    out[n++] = c;
    ++p;
  }
  out[n] = '\0';
  return true;
}

} // namespace

bool tbRpcRequestId(const char *topic, size_t topic_len, char *id, size_t id_len)
{
  const size_t prefix = sizeof(kTbRpcRequestPrefix) - 1;
  if (topic == nullptr || id == nullptr || id_len == 0 || topic_len <= prefix ||
      memcmp(topic, kTbRpcRequestPrefix, prefix) != 0) {
    return false;
  }
  const size_t n = topic_len - prefix;
  if (n > kTbRpcIdMax || n + 1 > id_len) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    const char c = topic[prefix + i];
    if (c < '0' || c > '9') {
      return false;
    }
    id[i] = c;
  }
  id[n] = '\0';
  return true;
}

TbRpcMethod tbParseRpc(const char *json, TbRpcWifi *wifi, char *method_out, size_t method_len)
{
  if (method_out != nullptr && method_len > 0) {
    method_out[0] = '\0';
  }
  if (wifi != nullptr) {
    memset(wifi, 0, sizeof(*wifi));
  }
  if (json == nullptr || *skipSpace(json) != '{') {
    return TbRpcMethod::Invalid;
  }
  char method[32];
  if (!readString(valueOf(json, "method"), method, sizeof(method))) {
    return TbRpcMethod::Invalid;
  }
  if (method_out != nullptr && method_len > 0) {
    snprintf(method_out, method_len, "%s", method);
  }
  if (strcmp(method, "restart") == 0) {
    return TbRpcMethod::Restart;
  }
  if (strcmp(method, "checkOta") == 0) {
    return TbRpcMethod::CheckOta;
  }
  if (strcmp(method, "capturePPG") == 0) {
    return TbRpcMethod::CapturePpg;
  }
  if (strcmp(method, "setWifi") == 0) {
    if (wifi != nullptr) {
      const char *params = valueOf(json, "params");
      wifi->valid = params != nullptr && *params == '{' &&
                    readString(valueOf(params, "ssid"), wifi->ssid, sizeof(wifi->ssid)) &&
                    readString(valueOf(params, "password"), wifi->password, sizeof(wifi->password)) &&
                    wifi->ssid[0] != '\0' && wifi->password[0] != '\0' &&
                    // The same rules as the credentials of HMI,WIFI (PRB-149):
                    // an order the board could never join with is refused
                    // here, instead of being cut to fit and tried.
                    wifiCredentialsCheck(wifi->ssid, wifi->password) == WifiCredCheck::Ok;
      if (!wifi->valid) {
        memset(wifi->ssid, 0, sizeof(wifi->ssid));
        memset(wifi->password, 0, sizeof(wifi->password));
      }
    }
    return TbRpcMethod::SetWifi;
  }
  return TbRpcMethod::Unknown;
}

size_t tbRpcResponseTopic(const char *id, char *out, size_t len)
{
  if (id == nullptr || out == nullptr || len == 0) {
    return 0;
  }
  const int n = snprintf(out, len, "%s%s", kTbRpcResponsePrefix, id);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}

size_t tbRpcAnswer(const char *status, const char *reason, char *out, size_t len)
{
  if (status == nullptr || out == nullptr || len == 0) {
    return 0;
  }
  const int n = (reason != nullptr && reason[0] != '\0')
                    ? snprintf(out, len, "{\"status\":\"%s\",\"reason\":\"%s\"}", status, reason)
                    : snprintf(out, len, "{\"status\":\"%s\"}", status);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
