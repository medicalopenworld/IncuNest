// Registration of the unit in ThingsBoard (device provisioning), pure part
// (E1.3, step 3): the device name, the request, the reading of the answer and
// when to ask again. No ESP-IDF, so it builds and is tested on a PC.
//
// The same as the current firmware (Firmware/motherBoard/src/tasks/
// Wifi_OTA.cpp, WIFITBProvision() and WIFIProvisionResponse()), so that a
// unit keeps its device when it changes firmware:
//   - MQTT user "provision", topics /provision/request and /provision/response;
//   - device name "IncuNest-<serial>", and "IncuNest-<serial>_<n>" after the
//     server refused the name n times (it exists already), n = 1..3; after
//     the third refusal nothing more is asked until a restart;
//   - the answer: credentialsType ACCESS_TOKEN (credentialsValue is the token)
//     or MQTT_BASIC (credentialsValue.userName is used as the token, as
//     there); the token goes to NVS mb_gprs/token with mb_gprs/provisioned = 1.
// The key and the secret of provisioning are secrets: they come from a local
// file that is not versioned, never from the repository, and are never
// logged. Neither is the token.
#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr char kTbProvisionUser[]          = "provision";
constexpr char kTbProvisionRequestTopic[]  = "/provision/request";
constexpr char kTbProvisionResponseTopic[] = "/provision/response";
constexpr unsigned kTbProvisionMaxRetries  = 3; // PROVISION_MAX_RETRIES
// The access tokens of ThingsBoard are 20 characters; room for longer ones.
constexpr size_t kTbTokenMax = 64;

// "IncuNest-<serial>" (retry 0) or "IncuNest-<serial>_<retry>". Returns the
// length written, or 0 if out is too small (out is then empty).
size_t tbDeviceName(int32_t serial, unsigned retry, char *out, size_t len);

// The JSON of the request. The strings are escaped as JSON. Returns the
// length written, or 0 if out is too small or an argument is missing.
size_t tbProvisionRequest(const char *device_name, const char *key, const char *secret,
                          char *out, size_t len);

enum class TbProvisionAnswer : uint8_t {
  Token,      // registered: *token holds the token
  Refused,    // status is not SUCCESS (the name exists, a wrong key...)
  Unexpected, // SUCCESS with a credentials type this firmware does not use
  Malformed,  // not an answer of ThingsBoard, or a token that does not fit
};

const char *tbProvisionAnswerName(TbProvisionAnswer a);

// Reads the answer on /provision/response. token must hold kTbTokenMax + 1
// characters; it is cleared unless the answer is Token.
TbProvisionAnswer tbParseProvisionResponse(const char *json, char token[kTbTokenMax + 1]);

// When to send a request, and under which name. One request at a time: the
// next goes out only after the answer, or after kAnswerTimeoutMs without one
// (the connection is opened again by the caller).
class TbProvisionPolicy {
 public:
  static constexpr uint32_t kAnswerTimeoutMs = 30000;

  // A request is due now: the caller sends it, under retry().
  bool due(uint32_t now_ms) const;
  void sent(uint32_t now_ms);
  // The answer of the request in flight.
  void answer(TbProvisionAnswer a);
  // The suffix of the next name: 0 for "IncuNest-<sn>", then 1..3.
  unsigned retry() const { return retry_; }
  bool registered() const { return registered_; }
  // Every name refused: nothing more until a restart (as the current firmware).
  bool exhausted() const { return exhausted_; }

 private:
  unsigned retry_     = 0;
  bool in_flight_     = false;
  bool registered_    = false;
  bool exhausted_     = false;
  uint32_t sent_ms_   = 0;
};
