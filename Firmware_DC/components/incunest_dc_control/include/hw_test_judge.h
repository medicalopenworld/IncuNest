/*
 * The hardware test of the motherBoard (E1.5): what decides each step, as
 * pure logic. The task that runs the steps is in the motherBoard
 * (main/system/hw_test.cpp); the ids, states and lines of the link are those
 * of the current firmware (factory_test.h, shared by both boards).
 *
 * Differences with the current firmware, all on purpose (decided by Alex on
 * 2026-12-18, plan of E1.5):
 *   - Each run is judged by its own measurements. The current firmware judges
 *     the actuators by the new bits of HW_error, which is never cleared: a
 *     fault that was already there passes (finding PRB-107).
 *   - The heater is tested at duty 102 of 255 (40 %) for 4 s, not at full
 *     duty: what the board may take from J9. Its limits scale with the duty:
 *     at least 1.5 A x 102 / 255 = 0.6 A. The top is 6.5 A (13 A of the
 *     current firmware would let a short pass at 40 %, and 12 A at full duty,
 *     the most seen on the bench, is 4.8 A at 40 %).
 *   - The lamp is lit alone at duty 26 (10 %) for 3 s and must take at least
 *     0.05 A: a lamp wired the wrong way round takes none (0.000 A measured
 *     on the bench V19 on 2026-12-16, against 0.10 to 0.13 A the right way).
 *   - The safety cuts and the alarms stay active the whole time: the steps
 *     that switch something on use the short orders of the actuators module,
 *     which obey the alarm cut and their own current limits and end by
 *     themselves.
 *   - The buzzer is judged by the operator (state CONFIRM): the display of DC
 *     has no microphone to hear it.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "factory_test.h"
#include "fan_selftest.h"

inline constexpr float kHwStandbyMaxA      = 1.0f;   // SYS_STANDBY_CURRENT_MAX
inline constexpr uint32_t kHwStandbyMs     = 2000;
inline constexpr uint32_t kHwHeaterDuty    = 102;
inline constexpr uint32_t kHwHeaterOnMs    = 4000;
inline constexpr uint32_t kHwHeaterAvgMs   = 2000;   // the last part of the time on
inline constexpr float kHwHeaterMinA       = 0.6f;
inline constexpr float kHwHeaterMaxA       = 6.5f;
inline constexpr uint32_t kHwLampDuty      = 26;
inline constexpr uint32_t kHwLampOnMs      = 3000;
inline constexpr uint32_t kHwLampAvgMs     = 1500;
inline constexpr float kHwLampMinA         = 0.05f;
inline constexpr uint32_t kHwHumBaseMs     = 1000;
inline constexpr uint32_t kHwHumOnMs       = 3000;
inline constexpr uint32_t kHwHumAvgMs      = 1500;
inline constexpr float kHwHumMinDeltaA     = 0.020f; // HUMIDIFIER_USB_MIN_DELTA_MA
inline constexpr float kHwHumMaxDeltaA     = 0.800f;
inline constexpr uint32_t kHwHeapMinBytes  = 40u * 1024u;
inline constexpr float kHwSkinMinC         = 1.0f;
inline constexpr float kHwSkinMaxC         = 60.0f;
inline constexpr uint32_t kHwFreshMs       = 3000;   // a reading older than this does not count
inline constexpr uint32_t kHwHmiLostMs     = 5000;   // the display stops sending lines: the test ends
inline constexpr uint32_t kHwBatteryMaxMs  = 6u * 60u * 1000u;

struct HwJudgement {
  FtestStatus status;
  char detail[FTEST_DETAIL_MAX + 1];
};

// Average of the samples of a reading that come in after start(): a sample
// counts once, when its sequence number moves.
class HwAverage {
 public:
  void start(uint32_t seq)
  {
    seq_ = seq;
    sum_ = 0.0;
    n_   = 0;
  }
  void add(uint32_t seq, float value)
  {
    if (seq != seq_) {
      seq_ = seq;
      sum_ += value;
      n_++;
    }
  }
  bool any() const { return n_ > 0; }
  float mean() const { return n_ > 0 ? static_cast<float>(sum_ / n_) : 0.0f; }
  uint32_t count() const { return n_; }

 private:
  uint32_t seq_ = 0;
  double sum_   = 0.0;
  uint32_t n_   = 0;
};

HwJudgement hwJudgeStandby(bool have, float amps);
HwJudgement hwJudgeFan(const FanTestReport &report);
HwJudgement hwJudgeFanRpm(const FanTestReport &report);
HwJudgement hwJudgeHeater(bool have, float amps, bool stopped);
HwJudgement hwJudgeLamp(bool have, float amps, bool stopped);
HwJudgement hwJudgeHumidifier(bool have, float delta_amps, bool usb_fault, bool stopped);
HwJudgement hwJudgeHeap(uint32_t free_bytes, const char *fw);
HwJudgement hwJudgeSkin(bool fresh, bool valid, float celsius);

// The four 2G steps, from the state of the modem task. Each one is asked
// again until it says something other than FTEST_RUNNING; elapsed_ms counts
// from the start of the battery, as the timers of the current firmware.
inline constexpr uint32_t kHwGsmAtMs     = 45000; // gsm_at
inline constexpr uint32_t kHwGsmSimMs    = 15000; // gsm_sim
inline constexpr uint32_t kHwGsmSignalMs = 15000; // gsm_signal
inline constexpr uint32_t kHwGsmNetMs    = 30000; // gsm_net, FTEST_CONN_TIMEOUT_MS

struct HwModemView {
  bool enabled;   // the 2G is built in and was started
  bool answered;  // the modem answered AT since the boot
  bool sim_ready; // +CPIN: READY since the boot
  bool pin;       // the SIM asks for a PIN or a PUK
  int csq;        // 0..31, 99 unknown, -1 not read
  int reg;        // +CREG stat, -1 not read
  bool ppp;       // the data link is up
  bool wifi_up;
};

HwJudgement hwJudgeGsmAt(const HwModemView &v, uint32_t elapsed_ms);
HwJudgement hwJudgeGsmSim(const HwModemView &v, uint32_t elapsed_ms);
// sim_ok: GSM_SIM passed. Without WiFi only, as the current firmware: with
// WiFi the unit does not need the 2G to leave the factory.
HwJudgement hwJudgeGsmSignal(const HwModemView &v, uint32_t elapsed_ms, bool sim_ok);
HwJudgement hwJudgeGsmNet(const HwModemView &v, uint32_t elapsed_ms, bool sim_ok);

// The step ACTUATORS of the current firmware is fan, heater and lamp
// together: the worst of the three, and the detail of the first that is not
// a pass (or of the fan if all pass).
HwJudgement hwCombine(const HwJudgement &a, const HwJudgement &b, const HwJudgement &c);

// A judgement with a fixed text.
HwJudgement hwMake(FtestStatus status, const char *detail);

// The count of FTEST_DONE.
struct HwTally {
  unsigned pass = 0;
  unsigned fail = 0;
  unsigned skip = 0;
  unsigned warn = 0;
  void add(FtestStatus st);
};
