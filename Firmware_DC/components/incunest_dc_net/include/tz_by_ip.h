// The time zone from the public IP address, pure part (E1.3, step 2).
//
// The current firmware asks http://ip-api.com/json/ in clear (no HTTPS on its
// free tier). DC asks over HTTPS, validating the server certificate
// (decision 7 of the plan of E1.3: nothing in clear). The service answers in
// the format of the World Time API: raw_offset and dst_offset, in seconds.
// Which service the product uses is still to be decided (README).
#pragma once

#include <stdint.h>

// Reads raw_offset + dst_offset (seconds) of a World Time API answer and
// gives the offset in quarters of an hour, as tz_source keeps it. False if a
// field is missing, the sum is not a whole number of quarters, or it is
// outside UTC-12..UTC+14.
bool tzParseWorldTimeOffset(const char *json, int *out_quarters);

// When to ask. As the current firmware: at once when the link comes up, every
// 5 min while there is no answer, every 24 h once there is one.
class TzPoll {
 public:
  static constexpr uint32_t kRetryMs   = 5u * 60u * 1000u;
  static constexpr uint32_t kRefreshMs = 24u * 60u * 60u * 1000u;

  // Whether to ask now; when it is, it counts as asked.
  bool due(bool link_up, uint32_t now_ms);
  // The answer of the last request.
  void result(bool ok);
  bool resolved() const { return resolved_; }

 private:
  bool asked_     = false;
  bool resolved_  = false;
  uint32_t last_  = 0;
};
