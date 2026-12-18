/*
 * The hardware test as the display sees it (E1.5): what the motherBoard has
 * said of each step (CTRL,FTEST, CTRL,FTEST_DONE, CTRL,FTEST_REJECT). Pure
 * logic: the link task feeds it under its lock and the screen reads a copy.
 *
 * The steps of the display itself (FTEST_HMI_*) are not run in DC: only those
 * of the motherBoard.
 */
#pragma once

#include <cstdint>

#include "factory_test.h"

class DispHwTest {
 public:
  enum class Phase : uint8_t {
    Idle,     // never started, or closed
    Waiting,  // START sent, nothing back yet
    Running,  // lines coming
    Done,     // CTRL,FTEST_DONE
    Rejected, // CTRL,FTEST_REJECT
    NoAnswer, // nothing within FTEST_MB_RESPONSE_TIMEOUT_MS of START
    Stopped,  // ABORT sent, or the link was lost while running
  };

  struct Row {
    bool seen;      // a line for this step came in this run
    uint8_t status; // FtestStatus
    char detail[FTEST_DETAIL_MAX + 1];
  };

  void start(uint32_t now_ms);
  void stop();
  void close();
  void onResult(const FtestResult &r, uint32_t now_ms);
  void onDone(unsigned pass, unsigned fail, unsigned skip, unsigned warn);
  void onReject(FtestReject r);
  // Each turn of the link task: the answer that never came.
  void poll(uint32_t now_ms);

  Phase phase() const { return phase_; }
  FtestReject reject() const { return reject_; }
  const Row &row(unsigned id) const { return rows_[id < FTEST_MB_COUNT ? id : 0]; }
  // The step that waits for the operator (state CONFIRM), FTEST_ID_NONE if none.
  unsigned confirmId() const { return confirm_id_; }
  void confirmed() { confirm_id_ = FTEST_ID_NONE; }
  unsigned pass() const { return pass_; }
  unsigned fail() const { return fail_; }
  unsigned skip() const { return skip_; }
  unsigned warn() const { return warn_; }
  // Goes up with every change, so that a screen repaints only then.
  uint32_t seq() const { return seq_; }

 private:
  Phase phase_         = Phase::Idle;
  FtestReject reject_  = FTEST_REJECT_BUSY;
  Row rows_[FTEST_MB_COUNT] = {};
  unsigned confirm_id_ = FTEST_ID_NONE;
  unsigned pass_ = 0, fail_ = 0, skip_ = 0, warn_ = 0;
  uint32_t started_ms_ = 0;
  uint32_t seq_        = 0;
};
