// The WiFi of the motherBoard, pure part: what the network task decides,
// without ESP-IDF, so that it builds and is tested on a PC (host_tests).
//
// What the current firmware does and how DC differs is in the README of this
// component. In short: the credentials come from the display (HMI,WIFI) or
// from the NVS namespace mb_wifi (keys ssid and password, the same as the
// current firmware); a station only, no power save; one attempt every 30 s
// while there is no link; the bars and commStatus of CTRL,STATE with the same
// thresholds as the current firmware.
#pragma once

#include <stddef.h>
#include <stdint.h>

// 802.11: an SSID is 1..32 bytes. A WPA passphrase is 8..63 printable
// characters, or 64 hexadecimal digits for the raw key; an open network has
// no password at all.
constexpr size_t kWifiSsidMax     = 32;
constexpr size_t kWifiPasswordMax = 64;

struct WifiCredentials {
  char ssid[kWifiSsidMax + 1];
  char password[kWifiPasswordMax + 1];
};

enum class WifiCredCheck : uint8_t {
  Ok,
  NoSsid,         // empty
  SsidTooLong,    // more than 32 bytes
  BadPassword,    // neither empty, nor 8..63 printable, nor 64 hex digits
  NotALine,       // not HMI,WIFI,<ssid>,<password>
};

const char *wifiCredCheckName(WifiCredCheck c);

// Checks a pair of credentials. Neither string is logged anywhere by this
// module (the current firmware logs the password: finding PRB-37).
WifiCredCheck wifiCredentialsCheck(const char *ssid, const char *password);

// HMI,WIFI,<ssid>,<password> as the display sends it (no escaping): the SSID
// runs to the first comma and the password is the rest of the line, commas
// and spaces included, without the line end. The current firmware reads the
// password with %63s and cuts it at the first space. On success *out holds
// both strings; on failure *out is cleared. An SSID with a comma cannot be
// sent by the display, here as in the current firmware.
WifiCredCheck wifiParseHmiLine(const char *line, WifiCredentials *out);

// Clears the credentials, password included, so that no copy is left behind.
void wifiCredentialsWipe(WifiCredentials *c);

// linkBars of CTRL,STATE for a WiFi link, LinkBarsFromWifiRssi() of the
// current firmware: >= -55 dBm 4, >= -65 3, >= -75 2, >= -85 1, below 0.
int wifiBarsFromRssi(int rssi_dbm);

// commStatus of CTRL,STATE: COMM_STATUS_WIFI_SERVER with a server, otherwise
// COMM_STATUS_WIFI; COMM_STATUS_NONE without a WiFi link (no 2G yet, E1.4).
// Unlike the current firmware, the server flag is the live state of the
// server link: there it stays up once MQTT connected, until the WiFi drops.
int wifiCommStatus(bool wifi_up, bool server_up);

// When to try to join the network. One attempt every 30 s while there is no
// link (TX_WIFI_RECONNECT_MS of the current firmware), the first at once.
// Unlike the current firmware, the first two attempts that fail after the
// link was last up (or after new credentials) are retried sooner, 2 s and 5 s
// after the failure: right after a restart the first attempt often fails
// (reason 2, AUTH_EXPIRE, seen on the V19) and the unit would stay 30 s
// without network for nothing. Two only, so a refusal storm (ASSOC_TOOMANY)
// still settles at one attempt every 30 s.
// The library does not reconnect by itself: on a refusal storm that floods
// the event loop.
class WifiRetry {
 public:
  static constexpr uint32_t kPeriodMs     = 30000;
  static constexpr int kQuickRetries      = 2;
  static constexpr uint32_t kQuickMs[kQuickRetries] = {2000, 5000};

  // The link is up: nothing to try until it drops; the failures are forgotten.
  void linkUp();
  // The link dropped: the next attempt at its time (at once, as a rule: the
  // last attempt is that of the join).
  void linkDown();
  // An attempt ended without a link (the event of its failure).
  void failed(uint32_t now_ms);
  // Whether an attempt is due now; when it is, it counts as made.
  bool due(uint32_t now_ms);
  // A forced attempt now, and the period counts from here.
  void attemptNow(uint32_t now_ms);
  // New credentials: leave the current network and try the new one now, with
  // its own quick retries.
  void newNetwork(uint32_t now_ms);
  bool up() const { return up_; }
  int failures() const { return fails_; }

 private:
  bool up_            = false;
  bool ever_          = false;
  bool quick_         = false; // a quick retry is waiting for its time
  int fails_          = 0;     // failed attempts since the link was last up
  uint32_t last_ms_   = 0;     // the last attempt
  uint32_t failed_ms_ = 0;     // the last failure
};

// Which credentials to use. The display's (pending) are tried first, and kept
// in the NVS only once they join: the same as the current firmware. Unlike
// it, pending credentials that never join do not block the stored ones for
// ever (finding of the inventory: the current firmware tries them until a
// restart): after kPendingTries failed attempts the stored ones come back.
// With nothing stored to go back to they are kept and tried on (a hotspot
// typed in before it is switched on would be lost for nothing).
class WifiCredSelector {
 public:
  static constexpr int kPendingTries = 3;

  void setStored(const WifiCredentials &c);
  // New credentials from the display: they are tried next.
  void setPending(const WifiCredentials &c);
  // The credentials of the next attempt, or nullptr when there are none.
  // Counts the attempt for pending credentials.
  const WifiCredentials *next();
  // The link came up on the network ap_ssid. Returns true when the credentials
  // last handed out were pending and are those of that network: the caller
  // stores them in the NVS, and they become the stored ones. An address of
  // another network (a late event of the one being left) stores nothing.
  bool joined(const char *ap_ssid);
  bool hasStored() const { return stored_.ssid[0] != '\0'; }
  const WifiCredentials &stored() const { return stored_; }
  bool pending() const { return pending_.ssid[0] != '\0'; }
  bool lastWasPending() const { return last_pending_; }
  void wipe();

 private:
  WifiCredentials stored_  = {};
  WifiCredentials pending_ = {};
  int pending_tries_       = 0;
  bool last_pending_       = false;
};
