/*
 * IncuNest-DC display, stage D5: the baby wizard, the baby in charge and the
 * exit dialog, as pure logic.
 *
 * The wizard opens when a therapy is switched on and asks which baby it is
 * for, as the current display does (Firmware/Display_HMI: ui/BabyWizard.cpp,
 * ui/BabyExitDialog.cpp, state/patient_state.cpp). Here are its steps, what
 * it sends, what it waits for and how long; the screen (ui/baby_wizard.cpp)
 * only draws the step and hands the touches on.
 *
 * Differences from the current display, on purpose (approved by Alex on
 * 2026-12-15; Firmware_DC/docs/diferencias_ard_dc.md):
 *   - the set point proposed is put on the grid of the display and inside
 *     its range (dispWizardAirSetpoint);
 *   - SKIP tells the board that nobody was chosen (HMI,PROFILE_SELECT,0), and
 *     cancelling gives the board back the baby that was in charge;
 *   - NEW BABY with three active babies is refused;
 *   - every answer is matched with its order: the counts of the answers when
 *     the order went, and the seq it was about;
 *   - after a PROFILE_NEW without answer the list is asked again, so that a
 *     baby the board did create is seen and not created twice.
 *
 * No LVGL, no RTOS, no I/O.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "disp_board_state.h"
#include "disp_profile.h"

// --- The set point the wizard proposes ----------------------------------------
//
// The board proposes the middle of the range of neutral temperature, with one
// decimal: from 29.8 to 35.5 degrees C. The display can only order a set
// point on its grid (kDispAirMinTenths to kDispAirMaxTenths in steps of
// kDispAirStepTenths, decision A5; steps within the 0.5 degrees C of
// IEC 60601-2-19 201.7.4.2). The nearest grid value is taken, at most 0.1
// away; half way between two the lower one (less heat), and never outside the
// range.
int dispWizardAirSetpoint(int mid_tenths);

// --- What runs and for whom ------------------------------------------------------

// Any therapy on in the state of the board: temperature, humidity or lamp.
bool dispAnyTherapy(const DispState &s);

// The baby in charge while a therapy runs, 0 when there is none: with it the
// wizard does not ask again which baby it is.
uint32_t dispLiveBaby(const DispState &s);

enum class DispWizTarget : uint8_t { Air, Skin, Humidity, Phototherapy };

// What the TURN ON of the temperature starts: by skin only when the board was
// last regulating by skin, the switch of the skin mode is on and the probe is
// valid; by air otherwise.
DispWizTarget dispWizardThermalTarget(const DispState &s);

// --- Age of the baby in charge -------------------------------------------------
//
// The board says the age in days when it answers a weight; the display moves
// it on with its own clock (it keeps the identity only in RAM, decision A8,
// so no wall-clock time is needed). Unknown after a year without news.
struct DispBabyAge {
  bool known;
  unsigned life_days;
};
DispBabyAge dispBabyAge(bool known, unsigned age_days, uint32_t elapsed_s);

// The line under the name: fmt_age takes the corrected age in weeks, its odd
// days and the days of life as text ("CGA %u+%u - %sd"), fmt_gest the weeks
// ("GA %u wk"), fmt_days the days of life as text ("%sd old"). Days above 99
// read "99+". Empty when neither is known.
void dispFmtBabyDetail(unsigned gest_weeks, const DispBabyAge &age, const char *fmt_age,
                       const char *fmt_gest, const char *fmt_days, char *out, size_t len);

// --- When the exit dialog is offered ---------------------------------------------
//
// When the last therapy goes off after at least kMinOnMs on, with a baby in
// charge and nothing in the way (a HIGH alarm). One offer per switching off:
// if it is not made then, it is not made later.
class DispExitWatch {
 public:
  static constexpr uint32_t kMinOnMs = 5000;

  // With every current state of the board. Returns the baby to offer the
  // dialog for, or 0.
  uint32_t update(bool any_therapy, uint32_t active_seq, bool blocked, uint32_t now_ms);

 private:
  bool seen_         = false;
  bool on_           = false;
  uint32_t on_since_ = 0;
  uint32_t baby_     = 0; // in charge the last time a therapy was seen on
};

// --- The wizard ------------------------------------------------------------------

// How many answers of each kind the link has received, and the last ACK.
struct DispReplyCounts {
  uint32_t list, ack, range;
  uint32_t ack_value;
};

// What the wizard is told with every call that may send something.
struct DispWizIn {
  uint32_t now_ms;
  DispReplyCounts counts;
};

class DispWizard {
 public:
  static constexpr uint32_t kListWaitMs  = 2000; // one retry
  static constexpr uint32_t kAckWaitMs   = 3000; // no retry: a resend makes two babies
  static constexpr uint32_t kRangeWaitMs = 3000;
  static constexpr size_t kLineMax       = 64;

  enum class Step : uint8_t {
    Closed,
    LoadingList,   // PROFILE_LIST_REQ sent
    Choose,        // a baby of the list, NEW BABY or SKIP
    Name,
    Sex,
    Gest,
    WaitNewAck,    // PROFILE_NEW sent
    WaitSelectAck, // PROFILE_SELECT sent
    Weight,
    WaitRange,     // PROFILE_WEIGHT sent
    Age,           // the board has no time: the age is typed
    WaitRangeAge,  // PROFILE_AGE_MANUAL sent
    Summary,
  };

  // Something to tell the operator.
  enum class Note : uint8_t {
    None,
    NoBoard,     // no answer in time
    Refused,     // the board said no
    ListFailed,  // no list: the choice is shown empty
    ThreeActive, // NEW BABY with three active babies
    EnterName,
    GestRange,
    WeightRange,
    AgeRange,
  };

  enum class End : uint8_t { None, Cancelled, Start };

  // live_seq: dispLiveBaby(), the baby in charge of a running therapy. With
  // one the choice is skipped and that baby is selected again.
  void open(DispWizTarget target, uint32_t live_seq, const DispWizIn &in);

  // Every refresh while open, with the last list and range the link holds.
  void poll(const DispWizIn &in, const DispProfileList &list, const DispProfileRange &range);

  // Touches. Each is ignored on a step it does not belong to.
  void pickBaby(int index, const DispWizIn &in);
  void newBaby();
  void submitName(const char *text);
  void pickSex(uint8_t sex);
  void submitGest(const char *text, const DispWizIn &in);
  void submitWeight(const char *text, const DispWizIn &in);
  void noWeight(const DispWizIn &in);
  void submitAge(const char *text, const DispWizIn &in);
  void back();
  // SKIP: the therapy starts, in manual. Before a baby was identified, for
  // nobody; after, for that baby.
  void skip();
  // APPLY of the summary: the therapy starts, in air mode with the set point
  // proposed when there is one.
  void apply();
  // The X, CANCEL, or an alarm that takes the screen: nothing starts.
  void cancel();

  Step step() const { return step_; }
  bool isOpen() const { return step_ != Step::Closed; }
  DispWizTarget target() const { return target_; }
  const DispProfileList &list() const { return list_; }

  // The baby of this run. The name and the weeks are empty and 0 when the
  // baby in charge was selected again without the list (the screen knows it).
  bool identified() const { return identified_; }
  uint32_t seq() const { return seq_; }
  const char *name() const { return name_; }
  unsigned gestWeeks() const { return gest_; }
  // The age the board answered with the range, if it came.
  bool ageAnswered() const { return age_answered_; }
  unsigned ageDays() const { return age_days_; }

  // Summary: the range, and the set point APPLY would order (0: none).
  bool hasRange() const { return dispRangeUsable(range_); }
  const DispProfileRange &range() const { return range_; }
  int proposalTenths() const;

  Note takeNote();
  // The next line to send (no '\n'), false when there is none.
  bool takeOrder(char *line, size_t len);

  // How it ended; proposed() says whether Start comes with proposalTenths().
  End end() const { return end_; }
  bool proposed() const { return proposed_; }
  void acknowledgeEnd() { end_ = End::None; }

 private:
  static constexpr int kOrders = 3;

  void send(const char *line);
  void arm(const DispWizIn &in, uint32_t wait_ms);
  bool due(uint32_t now_ms) const;
  void askList(const DispWizIn &in);
  void forgetBaby();
  void onIdentified();
  void finish(bool proposed);

  Step step_            = Step::Closed;
  DispWizTarget target_ = DispWizTarget::Air;
  End end_              = End::None;
  bool proposed_        = false;
  Note note_            = Note::None;

  DispProfileList list_ = {};
  bool list_ok_         = false; // the list came from the board
  uint32_t live_seq_    = 0;     // in charge when the wizard opened
  bool touched_         = false; // the board was told of a baby in this run

  uint32_t seq_         = 0;
  bool identified_      = false;
  char name_[kDispBabyNameLen] = {};
  unsigned gest_        = 0;
  uint8_t sex_          = kDispSexNotRecorded;
  DispProfileRange range_ = {0, false, 0, -10, -10, -10, true};
  bool age_answered_    = false;
  unsigned age_days_    = 0;

  DispReplyCounts base_ = {};
  uint32_t deadline_    = 0;
  int retries_          = 0;

  char orders_[kOrders][kLineMax] = {};
  int n_orders_                   = 0;
};
