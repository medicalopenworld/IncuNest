// The WiFi of the motherBoard (E1.3): one network task owns the WiFi driver.
// Other tasks hand it credentials through a queue and read its state.
// The pure decisions are in components/incunest_dc_net (wifi_policy.h).
#pragma once

#include <stdbool.h>
#include <stdint.h>

struct WifiManagerStatus {
  bool started;         // the driver is up
  bool up;              // associated and with an IP address
  int rssi;             // dBm, while up
  int bars;             // linkBars of CTRL,STATE, -1 while down
  int comm_status;      // commStatus of CTRL,STATE
  bool has_stored;      // credentials in mb_wifi
  bool trying_pending;  // the last attempt used the display's credentials
  uint32_t attempts;    // attempts to join since start-up
  uint32_t joins;       // times the link came up
  uint32_t drops;       // times it went down
  int last_reason;      // reason of the last disconnection (wifi_err_reason_t)
  uint32_t ip;          // IPv4 address, network order, 0 while down
  bool ntp_synced;      // SNTP has brought the time at least once
  uint16_t dwell_days;  // wifi_dwell: distinct UTC days on this network
  uint32_t tz_requests; // HTTPS requests for the time zone by IP
  uint32_t tz_ok;       // of them, answered with a valid offset
  int tls_internal_peak; // most internal RAM a request took, approx. (bytes)
  int stack_free;        // least free stack of the network task so far (bytes)
};

// Starts the WiFi and the network task. Returns at once. With serial number 0
// the host name is incunest-dc-<last two bytes of the MAC>, otherwise
// IncuNest-<serial> as in the current firmware.
void wifiManagerStart(int32_t serial_number);

// Credentials from the display or from the server (RPC setWifi). They are
// copied into the queue and tried at once; stored in mb_wifi once they join.
// Returns false if they do not pass wifiCredentialsCheck() (wifi_policy.h),
// if the queue is full or if the task is not running.
bool wifiManagerSetCredentials(const char *ssid, const char *password);

// Bench only (HMI,WIFI_EN of the current firmware): leaves the WiFi for this
// long, to try the 2G. It comes back by itself, so the board is never lost.
constexpr uint32_t kWifiBenchPauseMaxS = 900;
bool wifiManagerBenchPause(uint32_t seconds);

WifiManagerStatus wifiManagerStatus(void);

// The time SNTP brought, as an epoch (UTC) of now, once per synchronisation:
// returns true and fills *epoch_utc only when there is a new one. The caller
// sets the clock through time_source (systemClockSet with NTP).
bool wifiManagerTakeNtpTime(uint32_t *epoch_utc);

// The offset (quarters of an hour) the time-zone-by-IP service gave, once:
// for the communication task, which hands it to tz_source as IP.
bool wifiManagerTakeTimeZone(int *quarters);
