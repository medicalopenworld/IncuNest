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
constexpr unsigned kDispAgeDaysMax   = 365; // the age typed by hand (BabyWizard.cpp)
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

// CTRL,PROFILE_RANGE,<seq>,<ageKnown>,<ageDays>,<lo>,<hi>,<mid>,<estimated>:
// the range of neutral temperature after a weight (or after the age typed by
// hand), for the wizard (stage D5). The temperatures in tenths of a degree C,
// as the board writes them ("%.1f"); without a range the board sends -1.0 and
// estimated = 1.
struct DispProfileRange {
  uint32_t seq;
  bool age_known;
  uint16_t age_days;
  int lo_tenths, hi_tenths, mid_tenths;
  bool estimated;
};
// A range the wizard may propose a set point from.
inline bool dispRangeUsable(const DispProfileRange &r)
{
  return !r.estimated && r.lo_tenths >= 0 && r.hi_tenths >= r.lo_tenths;
}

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
// seq 0: nobody (the SKIP of the wizard; the board of IncuNest-DC forgets the
// baby of an earlier wizard, the current board answers ACK 0 and changes
// nothing).
int dispBuildProfileSelect(char *buf, size_t len, uint32_t seq);
int dispBuildProfileWeight(char *buf, size_t len, uint32_t seq, unsigned grams); // 0: SKIP
int dispBuildProfileDischarge(char *buf, size_t len, uint32_t seq, uint8_t outcome,
                              uint8_t cause);
int dispBuildProfileAgeManual(char *buf, size_t len, uint32_t seq, unsigned days);
int dispBuildProfileKangaroo(char *buf, size_t len, uint32_t seq);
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
