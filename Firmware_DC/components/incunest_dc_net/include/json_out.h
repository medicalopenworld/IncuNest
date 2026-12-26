// A flat JSON object written into a caller's buffer, for the telemetry and
// attribute messages of ThingsBoard (E1.3, step 3). No ESP-IDF and no heap.
//
// Why not a JSON library here: the current firmware lost telemetry keys without
// notice when its document pool filled (see its comments around
// THINGSBOARD_FIELDS_AMOUNT). This writer has one limit, the buffer, and says
// so: once a member does not fit, the object is void and finish() returns 0.
#pragma once

#include <stddef.h>

class JsonOut {
 public:
  JsonOut(char *buf, size_t len);

  // Keys are the constants of telemetry_keys.h: plain ASCII, written as they
  // are. Values:
  //  - number(): a float with that many decimals; a value that is not finite
  //    is NOT written (JSON has no NaN, and an absent key is how the current
  //    firmware says "no value");
  //  - text(): escaped as a JSON string; a null pointer is not written.
  void number(const char *key, float value, int decimals);
  void integer(const char *key, long value);
  void boolean(const char *key, bool value);
  void text(const char *key, const char *value);

  // Members written so far.
  unsigned members() const { return members_; }
  bool overflowed() const { return overflow_; }

  // Closes the object. Returns its length; 0 if a member did not fit (the
  // buffer then holds an empty string). An object without members is "{}".
  size_t finish();

 private:
  void raw(const char *s, size_t n);
  void key(const char *key);

  char *buf_;
  size_t len_;
  size_t used_      = 0;
  unsigned members_ = 0;
  bool overflow_    = false;
  bool finished_    = false;
};
