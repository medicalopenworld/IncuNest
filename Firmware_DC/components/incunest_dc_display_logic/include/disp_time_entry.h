/*
 * Setting the time by hand (stage D6): the digits the operator types in the
 * ADJUST TIME dialog, the order to the board and its answer.
 *
 * Pure logic, tested on a PC (test_dc_disp_time_entry). As the current
 * display (Firmware/Display_HMI/src/ui/TimeDialog.cpp): ten digits, DD MM YY
 * HH MM, no seconds; the board takes them as the local time the operator
 * sees (HMI,SET_TIME, PROTOCOL.md) and answers CTRL,TIME_ACK,0 (accepted) or
 * 1. Unlike the current display, the operator picks the time zone too
 * (finding PRB-93): the board then knows the real UTC, and the time is not
 * shown hours off when another source gives the zone later.
 *
 * Unlike the current display, the wait for the answer has an end: after
 * kTimeoutMs the screen says the board did not answer; while it waits a
 * second order is refused; and an answer that nobody waits for is dropped,
 * so a late ACK cannot pass for the answer to the next order.
 */
#pragma once

#include <cstddef>
#include <cstdint>

constexpr int kDispTimeDigits  = 10;
constexpr int kDispTimeYearMin = 2021;
constexpr int kDispTimeYearMax = 2099;

struct DispTimeFields {
  int year; // four digits
  unsigned month, day, hour, minute;
};

// In the order the current display checks them: the first that fails.
enum class DispTimeCheck : uint8_t { Ok, Incomplete, Month, Year, Day, Hour, Minute };

// digits: the characters typed, NUL-terminated ("1512261740"). On Ok fills
// *out. *day_max, if given, gets the last day of the month typed (for the
// message of DispTimeCheck::Day), 0 when the month is not known.
DispTimeCheck dispTimeEntryCheck(const char *digits, DispTimeFields *out, unsigned *day_max);

// What the field shows: "DD/MM/YY HH:MM" with '_' for what is not typed yet.
void dispTimeEntryMask(const char *digits, char *out, size_t len);

// The time zone picked with a time typed by hand (finding PRB-93). None is
// proposed: until the operator touches the selector there is no zone, and
// the time cannot be sent. Whole hours with a touch each; the quarters, for
// the zones that have them (UTC+05:45), with another key.
class DispTzChoice {
 public:
  static constexpr int kMinQuarters = -48; // UTC-12:00
  static constexpr int kMaxQuarters = 56;  // UTC+14:00

  void reset() { chosen_ = false, quarters_ = 0; }
  bool chosen() const { return chosen_; }
  // Quarters of an hour east of UTC. 0 while nothing is chosen.
  int quarters() const { return quarters_; }
  // One hour up (dir > 0) or down. The first touch, of either key, picks
  // UTC+00:00: it is a choice too. Stays within the range.
  void stepHour(int dir);
  // The minutes of the zone: 00, 15, 30, 45 and back to 00, away from UTC.
  // The first touch picks UTC+00:00 as stepHour() does.
  void cycleMinutes();
  // "UTC+01:00", "UTC-03:30"; "UTC --:--" while nothing is chosen.
  void text(char *out, size_t len) const;

 private:
  bool chosen_  = false;
  int quarters_ = 0;
};

// "HMI,SET_TIME,YYYY,MM,DD,HH,MM,<tzq>\n": the local time typed and its zone
// in quarters of an hour east of UTC. Returns the characters written, 0 if
// it does not fit or the zone is out of range.
int dispBuildSetTime(const DispTimeFields &f, int tz_quarters, char *out, size_t len);

// "CTRL,TIME_ACK,<n>" (the line without '\n'), n a decimal number 0..255.
bool dispParseTimeAck(const char *line, int *result);

class DispTimeRequest {
 public:
  static constexpr uint32_t kTimeoutMs = 3000;

  enum class Status : uint8_t { Idle, Waiting, Accepted, Rejected, NoAnswer };

  // The order has just been sent. false, changing nothing, while Waiting.
  bool start(uint32_t now_ms);
  // A CTRL,TIME_ACK arrived. Dropped unless Waiting.
  void onAck(int result);
  // Call on every loop of the link task.
  void poll(uint32_t now_ms);
  Status status() const { return status_; }
  // The screen has shown Accepted, Rejected or NoAnswer: back to Idle.
  void acknowledge();

 private:
  Status status_       = Status::Idle;
  uint32_t started_ms_ = 0;
};
