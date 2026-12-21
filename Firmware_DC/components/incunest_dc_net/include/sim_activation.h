// Activation of the unit's Onomondo SIM in the hardware test (E1.4), pure
// part: what to ask the Onomondo API and what each answer means, without
// ESP-IDF, so that it builds and is tested on a PC.
//
// The SIMs leave the factory inactive on purpose (billing starts at
// activation) and the hardware test activates them, as in the current
// firmware (step sim_act, ftest_sim_activation.cpp). Same contract, checked
// by the current firmware against the live API on 2026-09-06:
//
//   GET   https://api.onomondo.com/sims/{iccid}  -> 200, JSON with "activated"
//   PATCH https://api.onomondo.com/sims/{iccid}  {"activated":true} -> 2xx
//
// Header "authorization: <key>", the raw key, no "Bearer". The API takes
// only Onomondo ICCIDs (prefix 894573), 19 or 20 digits.
//
// Kept from the current firmware: ask first and only PATCH when the SIM is
// not active; a request that gets no answer, 408, 429 or 5xx is repeated
// after 1.5 s while less than 60 s have passed since the start; any other
// refusal is final.
//
// Different on purpose: the key is not built into the firmware. It is read
// from NVS (mb_cfg, onomondo_key, the place the current firmware's own
// proposal gives it), so no image carries the key that opens every SIM of
// the fleet. A bench build may take it from the local Credentials.h.
#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr const char *kSimApiHost        = "api.onomondo.com";
constexpr const char *kSimOnomondoPrefix = "894573";
constexpr size_t kSimIccidMax            = 20;
constexpr size_t kSimKeyMin              = 8;
constexpr size_t kSimKeyMax              = 128;
constexpr uint32_t kSimRetryDelayMs      = 1500;  // SIM_RETRY_DELAY_MS
constexpr uint32_t kSimRetryBudgetMs     = 60000; // SIM_RETRY_BUDGET_MS
constexpr uint32_t kSimHttpTimeoutMs     = 10000; // SIM_HTTP_TIMEOUT_MS
constexpr uint32_t kSimStepBudgetMs      = 80000; // FTEST_SIM_ACT_TIMEOUT_MS

// The first run of 19 or 20 digits in the modem's answer to AT+CCID, into
// out (kSimIccidMax + 1 bytes). false when there is none.
bool simIccidFrom(const char *text, char *out, size_t len);

bool simIccidIsOnomondo(const char *iccid);

// A key as it comes from NVS: 8..128 printable characters, no spaces.
bool simKeyLooksValid(const char *key);

// "activated": true|false in the body of the GET. Text search on purpose:
// the body may come chunked and still hold the field whole.
bool simParseActivated(const char *body, bool *out);

// No answer (status 0), 408, 429 and 5xx are worth repeating.
bool simStatusTransient(int status);

enum class SimActResult : uint8_t {
  Running,
  AlreadyActive, // PASS
  Activated,     // PASS
  Error,         // FAIL: the API answered and the SIM is not active
  Unreachable,   // WARN: the state of the SIM is unknown
};

enum class SimActRequest : uint8_t { None, Get, Patch };

struct SimAct {
  SimActResult result;
  SimActRequest pending;  // the request to send when the wait is over
  uint32_t start_ms;
  uint32_t wait_until_ms;
  bool waiting;
  uint8_t requests;       // sent, for the log
  char detail[24];
};

void simActBegin(SimAct *act, uint32_t now_ms);

// The request to send now; None while waiting between tries or once done.
SimActRequest simActDue(SimAct *act, uint32_t now_ms);

// The answer to the request just sent: status 0 when no HTTP status line came
// back (DNS, TCP, TLS or a cut answer). body may be nullptr.
void simActAnswer(SimAct *act, uint32_t now_ms, int status, const char *body);

const char *simActResultName(SimActResult result);
