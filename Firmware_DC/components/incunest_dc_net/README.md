# incunest_dc_net: the WiFi of the motherBoard (E1.3)

Pure part, built and tested on a PC (`host_tests/test_dc_wifi_policy`):
checking and parsing the credentials, the bars and `commStatus` of
`CTRL,STATE`, when to try to join, and which credentials to use. The network
task that owns the WiFi driver is `motherBoard/main/system/wifi_manager`.

## Kept from the current firmware

- Credentials from the display (`HMI,WIFI,<ssid>,<password>`) and from the
  NVS namespace `mb_wifi`, keys `ssid` and `password` (strings): a board moves
  between firmwares and keeps its network.
- Credentials from the display are tried first and stored in `mb_wifi` only
  once they join.
- A station only, no power save (mobile hotspots drop stations that sleep),
  no automatic reconnection of the driver (refusal storms flood the event
  loop): one attempt every 30 s while there is no link (`TX_WIFI_RECONNECT_MS`).
- Bars from the RSSI with the same thresholds (`LinkBarsFromWifiRssi()`):
  >= -55 dBm 4, >= -65 3, >= -75 2, >= -85 1, below 0.
- `commStatus` 3 with WiFi, 4 with WiFi and server, 0 without a link.
- The time from SNTP (`pool.ntp.org`, `time.nist.gov`) ranks as NTP in
  `time_source`, below a manual time.
- The days on the same network (`wifi_dwell`, keys `dw_ssid`, `dw_first`,
  `dw_day`, `dw_days` of `mb_wifi`), written only when they change.

## Different on purpose

- **The password never reaches the log** (the current firmware logs it on
  `HMI,WIFI`: finding H-37) and is not sent back to the display (the current
  firmware sends `CTRL,WIFI,<ssid>,<password>` in clear after an RPC
  `setWifi`).
- **Only the network task touches the WiFi driver.** The current firmware
  calls `wifiInit()` from the communication task on `HMI,WIFI` while the
  OTA task also uses the driver; here the line is checked and handed over
  through a queue.
- **Credentials are checked** (802.11: SSID 1..32 bytes; password empty, 8..63
  printable characters or 64 hexadecimal digits). The current firmware takes
  anything and tries it.
- **The password is the rest of the line**, commas and spaces included. The
  current firmware reads it with `%63s` and cuts it at the first space.
- **Credentials that never join give way to the stored ones** after three
  attempts (about 90 s). In the current firmware they block the stored ones
  until a restart.
- **No compiled-in network** (`WIFI_SSID`/`WIFI_PASSWORD` of `Credentials.h`):
  no secret in the firmware image.
- **SNTP does not set the clock by itself.** The time it brings goes to the
  communication task, which sets it through `time_source` like any other
  source; the current firmware lets SNTP call `settimeofday()` and records the
  source afterwards.
- **`commStatus` follows the live state of the server link** (once there is a
  server client). In the current firmware it stays at 4 if MQTT drops while
  the WiFi stays up.

## Not here yet

ThingsBoard (provisioning, telemetry, RPC, attributes), the time zone by IP,
OTA by ThingsBoard, the crash report and Drive: the next steps of E1.3.
