/*
 * IncuNest-DC display, stage D4: the baby profiles as the display sees them.
 *
 * Reading the replies of the board (CTRL,PROFILE_LIST / ACK / RANGE /
 * HISTORY, CTRL,WEIGHT_HISTORY), building the orders (HMI,PROFILE_* and
 * HMI,WEIGHT_HISTORY_REQ), checking what the operator typed and formatting
 * what is shown, as the current display does (Firmware/Display_HMI:
 * tasks/CommTask.cpp, ui/BabyHistory.cpp, ui/InputKeypad.cpp,
 * modules/patient/patient_session.cpp). The board side is
 * incunest_dc_logic/modules/baby_profile/baby_profile_protocol: the host
 * tests read what its builders write.
 *
 * Differences from the current display, on purpose:
 *   - fields are split strictly (an empty name does not shift the others, as
 *     with strtok_r) and the count must match n exactly;
 *   - a malformed line is refused whole; the caller logs its tag, never the
 *     line (it carries names; decision A8: the name only in RAM, never in a
 *     log).
 *
 * Pure logic: no LVGL, no RTOS, no I/O.
 */
#pragma once

#include <cstddef>
#include <cstdint>

// As the board (baby_profile_core.h): 23 characters and the NUL.
constexpr size_t kDispBabyNameLen   = 24;
constexpr int kDispBabyActiveMax    = 3;
constexpr int kDispBabyHistoryPage  = 10;
constexpr int kDispWeightPointsMax  = 50;
// What the operator may type (current display, BabyHistory.cpp).
constexpr unsigned kDispGestWeeksMin = 20;
constexpr unsigned kDispGestWeeksMax = 40;
constexpr unsigned kDispWeightGMin   = 400;
constexpr unsigned kDispWeightGMax   = 5000;
// Sex codes, ISO/IEC 5218 (as the board).
constexpr uint8_t kDispSexNotRecorded = 0;
constexpr uint8_t kDispSexBoy         = 1;
constexpr uint8_t kDispSexGirl        = 2;
// Discharge outcomes and causes (as the board).
constexpr uint8_t kDispOutcomeUnknown     = 0;
constexpr uint8_t kDispOutcomeSurvived    = 1;
constexpr uint8_t kDispOutcomeDeceased    = 2;
constexpr uint8_t kDispOutcomeTransferred = 3;
constexpr uint8_t kDispCauseMax           = 6;

struct DispBabyActive {
  uint32_t seq;
  char name[kDispBabyNameLen];
  uint8_t gest_weeks;
  uint16_t weight_g; // 0: not weighed
  uint16_t kangaroo;
  uint32_t photo_min, thermo_min, hum_min;
};

struct DispProfileList {
  uint8_t n;
  DispBabyActive b[kDispBabyActiveMax];
};

struct DispBabyArchived {
  uint32_t seq;
  char name[kDispBabyNameLen];
  uint8_t gest_weeks;
  uint16_t last_weight_g;
  uint32_t admission_epoch, discharge_epoch; // UTC, 0: unknown
  uint8_t outcome, cause;
  uint16_t kangaroo;
  uint32_t photo_min, thermo_min, hum_min;
};

struct DispProfileHistory {
  uint32_t page, total;
  uint8_t n;
  DispBabyArchived b[kDispBabyHistoryPage];
};

struct DispWeightPoint {
  uint16_t day;
  uint16_t grams;
};

struct DispWeightHistory {
  uint32_t seq;
  uint8_t n;
  DispWeightPoint p[kDispWeightPointsMax];
};

// The range of neutral temperature after a weight. The Babies screen only
// needs to know that it came (the current one drops it: the set point is the
// wizard's, stage D5).
struct DispProfileRange {
  uint32_t seq;
};

bool dispParseProfileList(const char *line, DispProfileList *out);
bool dispParseProfileAck(const char *line, uint32_t *seq);
bool dispParseProfileRange(const char *line, DispProfileRange *out);
bool dispParseProfileHistory(const char *line, DispProfileHistory *out);
bool dispParseWeightHistory(const char *line, DispWeightHistory *out);

// Orders, one line each without '\n' (the sender adds it). Each returns the
// length, or 0 when buf is too small or a value cannot be sent.
int dispBuildProfileListReq(char *buf, size_t len);
int dispBuildProfileNew(char *buf, size_t len, const char *name, unsigned gest_weeks);
int dispBuildProfileSex(char *buf, size_t len, uint32_t seq, uint8_t sex);
int dispBuildProfileSelect(char *buf, size_t len, uint32_t seq);
int dispBuildProfileWeight(char *buf, size_t len, uint32_t seq, unsigned grams); // 0: SKIP
int dispBuildProfileDischarge(char *buf, size_t len, uint32_t seq, uint8_t outcome,
                              uint8_t cause);
int dispBuildProfileHistoryReq(char *buf, size_t len, uint32_t page);
int dispBuildWeightHistoryReq(char *buf, size_t len, uint32_t seq);

// What was typed on the keypad. A name: spaces trimmed at both ends, at least
// one character, only A..Z and space (what the keypad offers; a comma would
// break the line), cut to kDispBabyNameLen - 1. A number: digits only, at most
// 99999, within [lo, hi].
bool dispReadBabyName(const char *text, char *out, size_t len);
bool dispReadNumber(const char *text, unsigned lo, unsigned hi, unsigned *out);

// "45m", "3h", "3h 20m" (patient_fmt_minutes).
void dispFmtMinutes(uint32_t minutes, char *out, size_t len);
// "YYYY-MM-DD" of a UTC epoch moved by offset_s (local time), or "--" for 0.
void dispFmtDate(uint32_t epoch, int32_t offset_s, char *out, size_t len);

// Axes of the weight chart (BabyHistory.cpp): Y from the lightest minus
// 100 g to the heaviest plus 199 g, both rounded down to 100 g; X by day
// when any point is past day 0, else by sample number; at most 5 ticks and
// never more than whole values fit.
struct DispWeightAxes {
  int y_min, y_max;
  bool by_day;
  int x_max;
  int x_ticks;
};
bool dispWeightAxes(const DispWeightHistory &h, DispWeightAxes *out); // false: no points
