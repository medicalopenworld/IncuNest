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
};

// Starts the WiFi and the network task. Returns at once. With serial number 0
// the host name is incunest-dc-<last two bytes of the MAC>, otherwise
// IncuNest-<serial> as in the current firmware.
void wifiManagerStart(int32_t serial_number);

// Credentials from the display, already checked (wifi_policy.h). They are
// copied into the queue and tried at once; stored in mb_wifi once they join.
// Returns false if the queue is full or the task is not running.
bool wifiManagerSetCredentials(const char *ssid, const char *password);

WifiManagerStatus wifiManagerStatus(void);

// The time SNTP brought, as an epoch (UTC) of now, once per synchronisation:
// returns true and fills *epoch_utc only when there is a new one. The caller
// sets the clock through time_source (systemClockSet with NTP).
bool wifiManagerTakeNtpTime(uint32_t *epoch_utc);
