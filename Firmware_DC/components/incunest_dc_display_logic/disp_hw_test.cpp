#include "disp_hw_test.h"

#include <cstring>

void DispHwTest::start(uint32_t now_ms)
{
  memset(rows_, 0, sizeof(rows_));
  phase_      = Phase::Waiting;
  confirm_id_ = FTEST_ID_NONE;
  pass_ = fail_ = skip_ = warn_ = 0;
  started_ms_ = now_ms;
  seq_++;
}

void DispHwTest::stop()
{
  if (phase_ == Phase::Waiting || phase_ == Phase::Running) {
    phase_      = Phase::Stopped;
    confirm_id_ = FTEST_ID_NONE;
    seq_++;
  }
}

void DispHwTest::close()
{
  phase_      = Phase::Idle;
  confirm_id_ = FTEST_ID_NONE;
  seq_++;
}

void DispHwTest::onResult(const FtestResult &r, uint32_t)
{
  if (phase_ != Phase::Waiting && phase_ != Phase::Running) {
    return; // a line of a run that is no longer looked at
  }
  if (!ftest_id_is_mb(r.id)) {
    return;
  }
  phase_    = Phase::Running;
  Row &row  = rows_[r.id];
  row.seen  = true;
  row.status = static_cast<uint8_t>(r.status);
  memcpy(row.detail, r.detail, sizeof(row.detail));
  row.detail[FTEST_DETAIL_MAX] = '\0';
  if (r.status == FTEST_CONFIRM) {
    confirm_id_ = r.id;
  } else if (confirm_id_ == r.id) {
    confirm_id_ = FTEST_ID_NONE;
  }
  seq_++;
}

void DispHwTest::onDone(unsigned pass, unsigned fail, unsigned skip, unsigned warn)
{
  if (phase_ != Phase::Waiting && phase_ != Phase::Running) {
    return;
  }
  phase_      = Phase::Done;
  confirm_id_ = FTEST_ID_NONE;
  pass_       = pass;
  fail_       = fail;
  skip_       = skip;
  warn_       = warn;
  seq_++;
}

void DispHwTest::onReject(FtestReject r)
{
  if (phase_ != Phase::Waiting) {
    return;
  }
  phase_  = Phase::Rejected;
  reject_ = r;
  seq_++;
}

void DispHwTest::poll(uint32_t now_ms)
{
  if (phase_ == Phase::Waiting && now_ms - started_ms_ >= FTEST_MB_RESPONSE_TIMEOUT_MS) {
    phase_ = Phase::NoAnswer;
    seq_++;
  }
}
