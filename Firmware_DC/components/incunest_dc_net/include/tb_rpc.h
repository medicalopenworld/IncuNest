#pragma once
/*
 * Server-side RPC of ThingsBoard over MQTT, pure part (E1.3 step 4).
 *
 * ThingsBoard sends a request on v1/devices/me/rpc/request/<id> with
 * {"method":"...","params":...} and waits for the answer on
 * v1/devices/me/rpc/response/<id>. The methods are those of the current
 * firmware over WiFi (Wifi_OTA.cpp): "restart", "setWifi", "checkOta" and
 * "capturePPG". Any other is answered "unsupported", so the dashboard does
 * not wait for a timeout.
 */
#include <stddef.h>

inline constexpr char kTbRpcRequestTopicFilter[] = "v1/devices/me/rpc/request/+";
inline constexpr char kTbRpcRequestPrefix[]      = "v1/devices/me/rpc/request/";
inline constexpr char kTbRpcResponsePrefix[]     = "v1/devices/me/rpc/response/";
inline constexpr size_t kTbRpcIdMax              = 12; // decimal request id
inline constexpr size_t kTbRpcPayloadMax         = 256;

enum class TbRpcMethod {
  Invalid,  // not a JSON object with a method
  Unknown,  // a method this firmware does not have
  Restart,
  SetWifi,
  CheckOta,   // ask for the fw_* attributes again (step 5)
  CapturePpg, // start a snapshot of the waveform
};

// setWifi parameters. Both are needed, as in the current firmware, and they
// must pass wifiCredentialsCheck() like those of HMI,WIFI: an SSID of 1 to 32
// bytes and a password of 8 to 63 printable characters. The current firmware
// takes any 1 to 63 characters each (PRB-149). No open network and no 64-digit
// raw key by this order: the current firmware does not take them either.
// Never logged.
struct TbRpcWifi {
  char ssid[64];
  char password[64];
  bool valid;
};

// The id of a request topic ("v1/devices/me/rpc/request/17" -> "17"):
// digits only, up to kTbRpcIdMax. topic need not end in '\0'.
bool tbRpcRequestId(const char *topic, size_t topic_len, char *id, size_t id_len);

// The method of a request, and for setWifi its parameters (wifi may be
// nullptr for the other methods). method_out gets the name (truncated) for
// the log, or "" if there is none.
TbRpcMethod tbParseRpc(const char *json, TbRpcWifi *wifi, char *method_out, size_t method_len);

// The answer topic for an id.
size_t tbRpcResponseTopic(const char *id, char *out, size_t len);

// {"status":"<status>"} or {"status":"<status>","reason":"<reason>"}.
size_t tbRpcAnswer(const char *status, const char *reason, char *out, size_t len);
