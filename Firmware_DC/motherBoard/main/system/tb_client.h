// The connection with ThingsBoard (E1.3, step 3): device provisioning and
// telemetry over MQTT, always with TLS and checking the certificate of the
// server (ESP-IDF certificate bundle). The pure decisions are in
// components/incunest_dc_net (tb_provision.h, tb_telemetry.h).
//
// Off unless CONFIG_INCUNEST_DC_TB is set: tbClientStart() then returns at
// once and the unit never contacts the server.
//
// Local, unversioned settings: motherBoard/Credentials.h (ignored by git, see
// the CMakeLists of main) gives DC_TB_HOST, the host of the server (kept out
// of the repository as in the current firmware; without it the client does
// not start), and DC_TB_PROVISION_DEVICE_KEY / DC_TB_PROVISION_DEVICE_SECRET.
// Without the key and the secret the unit cannot register, but connects with
// a token it already has. The key, the secret and the token are never logged.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tb_telemetry.h"

enum class TbClientState : uint8_t {
  Off,          // not built in, or not started
  NoSerial,     // serial number 0: no registration (as the current firmware)
  NoSecrets,    // no token and no provisioning secrets in this build
  WaitNetwork,  // no WiFi and no 2G
  Provisioning, // asking the server for a token
  Exhausted,    // every device name was refused: nothing until a restart
  Connecting,   // with a token, waiting for the broker
  Connected,    // telemetry flowing
};

const char *tbClientStateName(TbClientState s);

struct TbClientStatus {
  TbClientState state;
  TbPath path;              // how it goes out now: WiFi, 2G or neither
  bool has_token;
  bool secrets_built_in;
  unsigned provision_retry; // suffix of the device name in use
  uint32_t provision_requests;
  uint32_t connects;        // times the broker accepted the connection
  uint32_t disconnects;
  uint32_t refused;         // connections the broker refused
  int last_refusal_code;    // esp_mqtt_connect_return_code_t of the last refusal
  uint32_t telemetry_sent;
  uint32_t telemetry_failed;
  uint32_t telemetry_too_long; // messages that did not fit: a bug to fix
  uint32_t config_sent;
  uint32_t connects_2g;     // of the connections and messages above, over the 2G
  uint32_t telemetry_sent_2g;
  uint32_t open_ms;         // start to accepted by the broker, last connection
  uint32_t rpc_received;    // server-side RPC requests taken
  uint32_t rpc_dropped;     // requests lost: too long, in pieces, or the queue full
  uint32_t rpc_answered;    // answers handed to the connection
  int stack_free;           // least free stack of the task so far (bytes)
};

// Starts the client task. Call once, after wifiManagerStart(). Returns at
// once; does nothing unless CONFIG_INCUNEST_DC_TB is set.
void tbClientStart(int32_t serial_number);

TbClientStatus tbClientStatus(void);
