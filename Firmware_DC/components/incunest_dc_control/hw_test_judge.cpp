#include "hw_test_judge.h"

#include <cmath>
#include <cstdio>

HwJudgement hwMake(FtestStatus status, const char *detail)
{
  HwJudgement j = {};
  j.status      = status;
  snprintf(j.detail, sizeof(j.detail), "%s", detail != nullptr ? detail : "");
  return j;
}

namespace {

HwJudgement amps(FtestStatus status, const char *what, float a)
{
  HwJudgement j = {};
  j.status      = status;
  snprintf(j.detail, sizeof(j.detail), "%s%.2fA", what, static_cast<double>(a));
  return j;
}

int rank(FtestStatus st)
{
  switch (st) {
  case FTEST_FAIL:
    return 3;
  case FTEST_WARN:
    return 2;
  case FTEST_SKIP:
    return 1;
  default:
    return 0;
  }
}

} // namespace

HwJudgement hwJudgeStandby(bool have, float a)
{
  if (!have) {
    return hwMake(FTEST_FAIL, "no reading");
  }
  return amps((a <= kHwStandbyMaxA) ? FTEST_PASS : FTEST_FAIL, "", a);
}

HwJudgement hwJudgeFan(const FanTestReport &r)
{
  if (!r.done) {
    return hwMake(FTEST_FAIL, "fan: no result");
  }
  if (r.no_monitor) {
    return hwMake(FTEST_FAIL, "fan: no reading");
  }
  if (r.current_low) {
    return amps(FTEST_FAIL, "fan low ", r.amps);
  }
  if (r.current_high) {
    return amps(FTEST_FAIL, "fan high ", r.amps);
  }
  if (r.outlet_blocked) {
    return hwMake(FTEST_FAIL, "air outlet blocked");
  }
  return amps(FTEST_PASS, "fan ", r.amps);
}

HwJudgement hwJudgeFanRpm(const FanTestReport &r)
{
  if (!r.done || !r.feedback_decided) {
    return hwMake(FTEST_FAIL, "no result");
  }
  if (!r.has_feedback) {
    return hwMake(FTEST_FAIL, "no tachometer");
  }
  HwJudgement j = {};
  j.status      = r.rpm_low ? FTEST_FAIL : FTEST_PASS;
  snprintf(j.detail, sizeof(j.detail), "%.0f rpm", r.rpm);
  return j;
}

HwJudgement hwJudgeHeater(bool have, float a, bool stopped)
{
  if (stopped) {
    return hwMake(FTEST_FAIL, "heater: stopped");
  }
  if (!have) {
    return hwMake(FTEST_FAIL, "heater: no reading");
  }
  if (a < kHwHeaterMinA) {
    return amps(FTEST_FAIL, "heater low ", a);
  }
  if (a > kHwHeaterMaxA) {
    return amps(FTEST_FAIL, "heater high ", a);
  }
  return amps(FTEST_PASS, "heater ", a);
}

HwJudgement hwJudgeLamp(bool have, float a, bool stopped)
{
  if (stopped) {
    return hwMake(FTEST_FAIL, "lamp: stopped");
  }
  if (!have) {
    return hwMake(FTEST_FAIL, "lamp: no reading");
  }
  if (a < kHwLampMinA) {
    // Reversed or not plugged: no current either way.
    return amps(FTEST_FAIL, "lamp reversed/off ", a);
  }
  return amps(FTEST_PASS, "lamp ", a);
}

HwJudgement hwJudgeHumidifier(bool have, float delta, bool usb_fault, bool stopped)
{
  if (usb_fault) {
    return hwMake(FTEST_FAIL, "overload (USB_FAULT)");
  }
  if (stopped) {
    return hwMake(FTEST_FAIL, "stopped");
  }
  if (!have) {
    return hwMake(FTEST_FAIL, "no reading");
  }
  if (delta < kHwHumMinDeltaA) {
    return amps(FTEST_FAIL, "low +", delta);
  }
  if (delta > kHwHumMaxDeltaA) {
    return amps(FTEST_FAIL, "high +", delta);
  }
  return amps(FTEST_PASS, "+", delta);
}

HwJudgement hwJudgeHeap(uint32_t free_bytes, const char *fw)
{
  HwJudgement j = {};
  j.status      = (free_bytes >= kHwHeapMinBytes) ? FTEST_PASS : FTEST_FAIL;
  snprintf(j.detail, sizeof(j.detail), "%s heap %uKB", fw != nullptr ? fw : "",
           static_cast<unsigned>(free_bytes / 1024u));
  return j;
}

HwJudgement hwJudgeSkin(bool fresh, bool valid, float c)
{
  if (!fresh || !valid || !std::isfinite(c)) {
    return hwMake(FTEST_FAIL, "no probe reading");
  }
  HwJudgement j = {};
  j.status      = (c >= kHwSkinMinC && c <= kHwSkinMaxC) ? FTEST_PASS : FTEST_FAIL;
  snprintf(j.detail, sizeof(j.detail), "%.1f C", static_cast<double>(c));
  return j;
}

HwJudgement hwJudgeGsmAt(const HwModemView &v, uint32_t elapsed_ms)
{
  if (!v.enabled) {
    return hwMake(FTEST_SKIP, "2G off");
  }
  if (v.answered || v.sim_ready) {
    return hwMake(FTEST_PASS, "ok");
  }
  return elapsed_ms >= kHwGsmAtMs ? hwMake(FTEST_FAIL, "no answer") : hwMake(FTEST_RUNNING, "");
}

HwJudgement hwJudgeGsmSim(const HwModemView &v, uint32_t elapsed_ms)
{
  if (!v.enabled) {
    return hwMake(FTEST_SKIP, "2G off");
  }
  if (v.sim_ready) {
    return hwMake(FTEST_PASS, "ready");
  }
  if (v.pin) {
    return hwMake(FTEST_FAIL, "pin needed");
  }
  return elapsed_ms >= kHwGsmSimMs ? hwMake(FTEST_FAIL, "no sim") : hwMake(FTEST_RUNNING, "");
}

HwJudgement hwJudgeGsmSignal(const HwModemView &v, uint32_t elapsed_ms, bool sim_ok)
{
  if (!v.enabled) {
    return hwMake(FTEST_SKIP, "2G off");
  }
  if (!sim_ok) {
    return hwMake(FTEST_SKIP, "no sim");
  }
  if (v.wifi_up) {
    return hwMake(FTEST_SKIP, "wifi");
  }
  if (v.csq >= 1 && v.csq <= 31) {
    HwJudgement j = {};
    j.status      = FTEST_PASS;
    snprintf(j.detail, sizeof(j.detail), "csq %d", v.csq);
    return j;
  }
  return elapsed_ms >= kHwGsmSignalMs ? hwMake(FTEST_WARN, "no signal") : hwMake(FTEST_RUNNING, "");
}

HwJudgement hwJudgeGsmNet(const HwModemView &v, uint32_t elapsed_ms, bool sim_ok)
{
  if (!v.enabled) {
    return hwMake(FTEST_SKIP, "2G off");
  }
  if (!sim_ok) {
    return hwMake(FTEST_SKIP, "no sim");
  }
  if (v.ppp) {
    return hwMake(FTEST_PASS, "data");
  }
  if (elapsed_ms < kHwGsmNetMs) {
    return hwMake(FTEST_RUNNING, "");
  }
  // Why there is no link, which the current firmware does not say.
  if (v.reg == 3) {
    return hwMake(FTEST_WARN, "sim refused");
  }
  if (v.reg == 1 || v.reg == 5) {
    return hwMake(FTEST_WARN, "no data");
  }
  return hwMake(FTEST_WARN, "no network");
}

HwJudgement hwCombine(const HwJudgement &a, const HwJudgement &b, const HwJudgement &c)
{
  const HwJudgement *all[3] = {&a, &b, &c};
  const HwJudgement *worst  = &a;
  for (const HwJudgement *j : all) {
    if (rank(j->status) > rank(worst->status)) {
      worst = j;
    }
  }
  if (worst->status != FTEST_PASS) {
    return *worst; // the reason of the worst one
  }
  // All passed: every measured value, so the screen shows them all.
  HwJudgement out = *worst;
  // Joined by hand: the three may be longer than one detail, and the end is cut.
  size_t n = 0;
  for (int i = 0; i < 3; i++) {
    const HwJudgement *j = all[i];
    for (const char *p = (i == 0) ? "" : ", "; *p != '\0' && n + 1 < sizeof(out.detail); p++) {
      out.detail[n++] = *p;
    }
    for (const char *p = j->detail; *p != '\0' && n + 1 < sizeof(out.detail); p++) {
      out.detail[n++] = *p;
    }
  }
  out.detail[n] = '\0';
  return out;
}

void HwTally::add(FtestStatus st)
{
  switch (st) {
  case FTEST_PASS:
    pass++;
    break;
  case FTEST_FAIL:
    fail++;
    break;
  case FTEST_SKIP:
    skip++;
    break;
  case FTEST_WARN:
    warn++;
    break;
  default:
    break;
  }
}
