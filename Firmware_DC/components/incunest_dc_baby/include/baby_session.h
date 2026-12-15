/*
 * What the motherBoard does with the baby profiles while it runs: step C2 of
 * E1.2. Three things the current firmware keeps in its communication task
 * (Firmware/motherBoard/src/tasks/CommTask.cpp), here as pure logic on a
 * BabyStore:
 *   - the messages of the baby assistant of the display (HMI,PROFILE_* and
 *     HMI,WEIGHT_HISTORY_REQ) and their answers;
 *   - the baby in charge (activeSeq): the one the assistant chose, stamped
 *     when a therapy starts and cleared when the last one stops. It protects
 *     the profile from being evicted and goes in CTRL,STATE. Unlike the
 *     current firmware (stage D5 of the display, Alex 2026-12-15): the choice
 *     is used once, HMI,PROFILE_SELECT,0 chooses nobody, and a baby chosen
 *     while a therapy runs for nobody takes charge with the next command;
 *   - the minutes of each therapy (phototherapy, temperature, humidity) of
 *     each baby: added up in memory and written to the store when the therapy
 *     stops and every 10 minutes while it runs, never once a minute (flash
 *     wear).
 *
 * No locking: one task owns it (the communication task).
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "modules/baby_profile/baby_profile_protocol.h"
#include "baby_store.h"

// Longest answer: CTRL,PROFILE_HISTORY with 10 records and every field at its
// widest is some 1110 characters. The receive buffer of the display is the
// same 1280: keep both in step if a field is ever added.
constexpr size_t kBabyResponseMax = 1280;
constexpr uint32_t kBabyHistoryPageSize = 10;
constexpr uint32_t kBabyTherapyFlushMs  = 10u * 60u * 1000u;

// What a line did. No personal data in it: it may be logged.
struct BabyLineResult {
  BabyProtoMsgType type; // BABY_MSG_NONE: malformed, dropped whole
  uint32_t seq;          // the profile it was about; the new one for PROFILE_NEW
  bool ok;               // carried out (false: unknown seq, refused, out of flow)
  bool answered;         // a line was sent to the display
  bool discharged;       // a profile left for the history
};

class BabySession {
public:
  using SendFn = void (*)(const char *line);

  BabySession(BabyStore &store, SendFn send);

  // At start-up, after BabyStore::init(): whether a therapy is on already
  // (a reset that restores it).
  void begin(bool anyTherapyOn);

  // One line of the display that starts with "HMI,PROFILE_" or
  // "HMI,WEIGHT_HISTORY_REQ".
  BabyLineResult handleLine(const char *line);

  // With every valid command of the display, and when the board itself ends
  // the last therapy: is any therapy ordered on? What the assistant chose
  // since the last time (a baby, or nobody with HMI,PROFILE_SELECT,0) takes
  // charge on the edge to on, or on any command while a therapy runs with
  // nobody in charge; a baby in charge is never replaced while a therapy
  // runs. On the edge to off nobody is in charge and a choice not applied is
  // forgotten.
  void onCommand(bool anyTherapyNow);

  // Every pass of the task. photoExposure: the lamp really lit for the baby
  // (not just ordered, not a bench order, no lamp fault declared).
  void account(bool photoExposure, bool thermoOn, bool humidityOn, uint32_t nowMs);

  // After BabyStore::wipeAll(): the assistant in progress and the stretches of
  // therapy being counted belonged to babies that are gone.
  void forget();

  // The baby of the assistant in progress, and the weight answered for it.
  uint32_t wizardSeq() const { return wizardSeq_; }
  uint16_t wizardGrams() const { return wizardGrams_; }
  // Minutes written to the store since start-up, and those lost because the
  // baby had left its slot by then.
  uint32_t minutesCredited() const { return minutesCredited_; }
  uint32_t minutesLost() const { return minutesLost_; }

private:
  using CommitFn = bool (BabyStore::*)(uint32_t, uint32_t);
  struct Accumulator {
    bool wasOn;
    uint32_t sinceMs;   // start of the stretch not credited yet
    uint32_t creditSeq; // the baby the stretch belongs to
    CommitFn commit;
  };

  void flush(Accumulator &a, uint32_t nowMs);
  void update(Accumulator &a, bool on, uint32_t nowMs);
  void sendRange(uint32_t seq, bool ageKnown, uint16_t ageDays);
  void sendAck(uint32_t seq);

  BabyStore &store_;
  SendFn send_;
  uint32_t wizardSeq_   = 0;
  uint16_t wizardGrams_ = 0;
  bool choicePending_   = false; // wizardSeq_ (0: nobody) waits for a therapy
  bool anyTherapy_      = false;
  Accumulator photo_;
  Accumulator thermo_;
  Accumulator humidity_;
  uint32_t minutesCredited_ = 0;
  uint32_t minutesLost_     = 0;

  // Too large for the stack of the task.
  char resp_[kBabyResponseMax];
  BabyProfile page_[kBabyHistoryPageSize];
  BabyWeightPoint points_[BABY_WEIGHT_HISTORY_MAX_OUT];
};
