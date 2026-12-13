#include "wifi_policy.h"

#include <string.h>

#include "protocol.h"

namespace {

bool isHex(char c)
{
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool passwordOk(const char *p)
{
  const size_t n = strlen(p);
  if (n == 0) {
    return true; // open network
  }
  if (n == 64) {
    for (size_t i = 0; i < n; ++i) {
      if (!isHex(p[i])) {
        return false;
      }
    }
    return true;
  }
  if (n < 8 || n > 63) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(p[i]);
    if (c < 0x20 || c > 0x7E) {
      return false;
    }
  }
  return true;
}

// Volatile writes, so that the compiler does not drop the clearing of a
// buffer that is not read again.
void wipeBytes(void *p, size_t n)
{
  volatile unsigned char *b = static_cast<volatile unsigned char *>(p);
  while (n--) {
    *b++ = 0;
  }
}

} // namespace

const char *wifiCredCheckName(WifiCredCheck c)
{
  switch (c) {
    case WifiCredCheck::Ok:          return "ok";
    case WifiCredCheck::NoSsid:      return "no SSID";
    case WifiCredCheck::SsidTooLong: return "SSID longer than 32 bytes";
    case WifiCredCheck::BadPassword: return "password neither empty, nor 8-63 characters, nor 64 hex digits";
    case WifiCredCheck::NotALine:    return "not HMI,WIFI,<ssid>,<password>";
  }
  return "?";
}

WifiCredCheck wifiCredentialsCheck(const char *ssid, const char *password)
{
  if (ssid == nullptr || ssid[0] == '\0') {
    return WifiCredCheck::NoSsid;
  }
  if (strlen(ssid) > kWifiSsidMax) {
    return WifiCredCheck::SsidTooLong;
  }
  if (password == nullptr || !passwordOk(password)) {
    return WifiCredCheck::BadPassword;
  }
  return WifiCredCheck::Ok;
}

void wifiCredentialsWipe(WifiCredentials *c)
{
  if (c != nullptr) {
    wipeBytes(c, sizeof(*c));
  }
}

WifiCredCheck wifiParseHmiLine(const char *line, WifiCredentials *out)
{
  wifiCredentialsWipe(out);
  static const char kHead[] = "HMI,WIFI,";
  if (line == nullptr || out == nullptr || strncmp(line, kHead, sizeof(kHead) - 1) != 0) {
    return WifiCredCheck::NotALine;
  }
  const char *ssid  = line + sizeof(kHead) - 1;
  const char *comma = strchr(ssid, ',');
  if (comma == nullptr) {
    return WifiCredCheck::NotALine;
  }
  const size_t ssid_len = static_cast<size_t>(comma - ssid);
  const char *pass      = comma + 1;
  size_t pass_len       = strlen(pass);
  while (pass_len > 0 && (pass[pass_len - 1] == '\n' || pass[pass_len - 1] == '\r')) {
    --pass_len;
  }
  if (ssid_len == 0) {
    return WifiCredCheck::NoSsid;
  }
  if (ssid_len > kWifiSsidMax) {
    return WifiCredCheck::SsidTooLong;
  }
  if (pass_len > kWifiPasswordMax) {
    return WifiCredCheck::BadPassword;
  }
  memcpy(out->ssid, ssid, ssid_len);
  memcpy(out->password, pass, pass_len);
  const WifiCredCheck check = wifiCredentialsCheck(out->ssid, out->password);
  if (check != WifiCredCheck::Ok) {
    wifiCredentialsWipe(out);
  }
  return check;
}

int wifiBarsFromRssi(int rssi_dbm)
{
  if (rssi_dbm >= -55) return 4;
  if (rssi_dbm >= -65) return 3;
  if (rssi_dbm >= -75) return 2;
  if (rssi_dbm >= -85) return 1;
  return 0;
}

int wifiCommStatus(bool wifi_up, bool server_up)
{
  if (!wifi_up) {
    return COMM_STATUS_NONE;
  }
  return server_up ? COMM_STATUS_WIFI_SERVER : COMM_STATUS_WIFI;
}

// --- WifiRetry -------------------------------------------------------------

constexpr uint32_t WifiRetry::kQuickMs[WifiRetry::kQuickRetries];

void WifiRetry::linkUp()
{
  up_    = true;
  fails_ = 0;
  quick_ = false;
}

void WifiRetry::linkDown()
{
  up_ = false;
}

void WifiRetry::failed(uint32_t now_ms)
{
  up_ = false;
  if (fails_ < 1000) {
    fails_++;
  }
  quick_     = fails_ <= kQuickRetries;
  failed_ms_ = now_ms;
}

bool WifiRetry::due(uint32_t now_ms)
{
  if (up_) {
    return false;
  }
  if (quick_ && static_cast<uint32_t>(now_ms - failed_ms_) >= kQuickMs[fails_ - 1]) {
    attemptNow(now_ms);
    return true;
  }
  if (ever_ && static_cast<uint32_t>(now_ms - last_ms_) < kPeriodMs) {
    return false;
  }
  attemptNow(now_ms);
  return true;
}

void WifiRetry::attemptNow(uint32_t now_ms)
{
  ever_    = true;
  quick_   = false;
  last_ms_ = now_ms;
}

void WifiRetry::newNetwork(uint32_t now_ms)
{
  up_    = false;
  fails_ = 0;
  attemptNow(now_ms);
}

// --- WifiCredSelector ------------------------------------------------------

void WifiCredSelector::setStored(const WifiCredentials &c)
{
  stored_ = c;
}

void WifiCredSelector::setPending(const WifiCredentials &c)
{
  pending_       = c;
  pending_tries_ = 0;
}

const WifiCredentials *WifiCredSelector::next()
{
  if (pending() && pending_tries_ >= kPendingTries && hasStored()) {
    wifiCredentialsWipe(&pending_); // never joined: back to the stored ones
  }
  if (pending()) {
    ++pending_tries_;
    last_pending_ = true;
    return &pending_;
  }
  last_pending_ = false;
  return hasStored() ? &stored_ : nullptr;
}

bool WifiCredSelector::joined(const char *ap_ssid)
{
  if (!last_pending_ || !pending()) {
    return false;
  }
  if (ap_ssid == nullptr || strncmp(ap_ssid, pending_.ssid, sizeof(pending_.ssid)) != 0) {
    return false;
  }
  stored_ = pending_;
  wifiCredentialsWipe(&pending_);
  pending_tries_ = 0;
  last_pending_  = false;
  return true;
}

void WifiCredSelector::wipe()
{
  wifiCredentialsWipe(&stored_);
  wifiCredentialsWipe(&pending_);
  pending_tries_ = 0;
  last_pending_  = false;
}
