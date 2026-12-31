# incunest_dc_net: the WiFi of the motherBoard (E1.3)

Pure part, built and tested on a PC (`host_tests/test_dc_wifi_policy`,
`host_tests/test_dc_tz_by_ip`, `host_tests/test_dc_tb_provision`): checking and parsing the credentials, the bars
and `commStatus` of `CTRL,STATE`, when to try to join, which credentials to
use, and reading the time zone the IP service gives and when to ask for it, and the registration in ThingsBoard
(`tb_provision.h`: device name, request, answer and when to ask again, the
same as the current firmware). The network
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
  Unlike the current firmware, the first two attempts that fail after the
  link was last up (or after new credentials) are retried 2 s and 5 s after
  the failure: right after a restart the first attempt often fails (reason 2,
  `AUTH_EXPIRE`, seen on the V19) and the unit stayed 30 s without network.
  A refusal storm still settles at one attempt every 30 s.
- Bars from the RSSI with the same thresholds (`LinkBarsFromWifiRssi()`):
  >= -55 dBm 4, >= -65 3, >= -75 2, >= -85 1, below 0.
- `commStatus` 3 with WiFi, 4 with WiFi and server, 0 without a link.
- The time from SNTP (`pool.ntp.org`, `time.nist.gov`) ranks as NTP in
  `time_source`, below a manual time.
- The time zone by IP ranks as IP in `tz_source`, below NITZ and a manual
  one; asked at once when the link comes up, every 5 min until it answers and
  every 24 h after that.
- The days on the same network (`wifi_dwell`, keys `dw_ssid`, `dw_first`,
  `dw_day`, `dw_days` of `mb_wifi`), written only when they change.

## Different on purpose

- **The registration does not stay stuck on a bad answer.** The current
  firmware waits for ever when the answer is not one it knows; here the same
  name is asked again after 30 s without a good answer. A refusal still
  moves to the next name, and after three refusals nothing more is asked
  until a restart, as there. The request is cleared from its buffer when it
  does not fit, so the secret is not left half written.

- **The password never reaches the log** (the current firmware logs it on
  `HMI,WIFI`: finding PRB-37) and is not sent back to the display (the current
  firmware sends `CTRL,WIFI,<ssid>,<password>` in clear after an RPC
  `setWifi`).
- **Only the network task touches the WiFi driver.** The current firmware
  calls `wifiInit()` from the communication task on `HMI,WIFI` while the
  OTA task also uses the driver; here the line is checked and handed over
  through a queue.
- **Credentials are checked** (802.11: SSID 1..32 bytes; password empty, 8..63
  printable characters or 64 hexadecimal digits). The current firmware takes
  anything and tries it. The RPC `setWifi` passes the same check (PRB-149);
  it still needs both an SSID and a password, as in the current firmware,
  so neither an open network nor a raw key can be set by that order.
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

- **The time zone by IP comes over HTTPS**, with the server certificate
  checked against the certificate bundle of ESP-IDF (decision 7 of the plan
  of E1.3: nothing in clear). The current firmware asks `ip-api.com` over
  plain HTTP, the only way its free tier allows, and does not allow a
  product. The service is **provisional**: `time.now` (World Time API
  format: `raw_offset` + `dst_offset`), which asks for a link back and whose
  general terms speak of non-commercial use. Which service the product uses
  (or a server of the project) is still to be decided. The answer carries the
  public IP address: it is never logged.
- **mbedTLS takes its memory from the PSRAM**
  (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`). Measured on the V19 on 2026-12-13:
  one TLS request took about 41 kB of internal RAM with the default (least
  internal RAM free since boot 75.9 kB), about 4.5 kB from the PSRAM (114.8
  kB), and it was no slower (2.0 s from the link coming up). The PSRAM is
  encrypted together with the flash once flash encryption is on (E1.5).

## Not here yet

The MQTT client of ThingsBoard (the registration is written and tested on
the PC but nothing uses it yet: it waits for the server, the keys and the
test serial number), telemetry, RPC, attributes, OTA by ThingsBoard,
the crash report and Drive: the next steps of E1.3. mbedTLS does not check
the dates of certificates (`CONFIG_MBEDTLS_HAVE_TIME_DATE` off, the default):
a board with no time yet must still reach the servers. To be weighed with the
TLS of ThingsBoard.

## The 2G link (E1.4)

`modem_link.h` is the pure part of the 2G link (`host_tests/test_dc_modem_link`):
what to do next with the SIM800C and what to do when it fails. The task that
owns the modem is `motherBoard/main/system/modem_manager`, behind
`CONFIG_INCUNEST_DC_MODEM` (off by default until the stage is finished).

Kept from the current firmware: the three APN and their order, 10 s between
them, the registration checked every 30 s with the link up, VBAT off at least
2 s, and no 2G for the session after a crash (`gprs_boot_policy`).

Different on purpose (DIF-172 to DIF-176): the modem is switched off and
tried again with a growing wait instead of a restart every 30 s; the reason
for no link is kept; no PIN is sent; two explicit "not registered" drop the
link, not one late answer; PPP with the network in the ESP32-S3.
