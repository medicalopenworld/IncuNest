/*
 * IncuNest-DC display, stage D3: the pulse oximeter as the board sends it.
 *
 * Three lines (contract in components/incunest_dc_spo2/include/spo2_link.h):
 *   CTRL,PROBE,<state>          state of the probe, 0..4
 *   CTRL,VIT,<hr>,<spo2>,<pi>   display quantities, once a second while the
 *                               probe is applied; 0 / 0.00 / nan = no value
 *   CTRL,PPG,<0..255>           one sample of the waveform, 50 a second
 *
 * Ported from the current display (Firmware/Display_HMI/src/modules/comm:
 * vit_msg and ppg_fifo; include/protocol/spo2_probe.h), without Arduino. The
 * readers are stricter than the current ones: a value out of its range makes
 * the line malformed instead of being cast.
 *
 * Pure logic: no hardware, no RTOS, no LVGL.
 */
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

// ProbeState of incunest_afe4490 as it travels in CTRL,PROBE (mirror of
// spo2_link.h on the board; a host test keeps the two equal).
inline constexpr uint8_t kDispProbeDisconnected = 0;
inline constexpr uint8_t kDispProbeApplied      = 2;
inline constexpr uint8_t kDispProbeMaxKnown     = 4;

// CTRL,VIT. hr and spo2: 0 = no value. pi: NaN = no value.
struct DispVit {
  uint16_t hr;  // bpm, 0..300
  uint8_t spo2; // %, 0..100
  float pi;     // %, NaN or 0..100
};

// "CTRL,VIT,<hr>,<spo2>[,<pi>]": hr and spo2 required (older boards sent two
// fields), extra fields ignored. false, and *out untouched, otherwise.
bool dispParseVit(const char *line, DispVit *out);

// "CTRL,PROBE,<state>", state 0..255 (an unknown state is kept as it came:
// dispProbeApplied() says what it means).
bool dispParseProbe(const char *line, uint8_t *state);

// "CTRL,PPG,<0..255>".
bool dispParsePpg(const char *line, uint8_t *sample);

// Only state 2 counts as a probe on the baby. Every other state, a state not
// in the contract and no state at all are "no contact" (rule of the current
// display, test_spo2_probe): an unknown value never shows numbers.
bool dispProbeApplied(bool known, uint8_t state);

// What the lock screen shows of the pulse oximeter.
struct DispVitalsText {
  bool show;     // the frame, the chart and the readings
  char pr[8];    // pulse rate, "--" without a value
  char spo2[8];
  char pi[8];
};

// A CTRL,VIT older than this is not current (the board sends one a second
// while the probe is applied).
inline constexpr uint32_t kDispVitStaleMs = 3000;

// Rules of the current display (UITask.cpp, lock screen), plus two of DC:
//   - shown only with the probe on the baby (state 2) and the link alive: a
//     link that went quiet would otherwise freeze the last figures on screen
//     (the current display has no timeout: it waits for a CTRL,PROBE);
//   - each reading "--" when 0 / not positive / NaN, or when the last
//     CTRL,VIT is older than kDispVitStaleMs;
//   - PR and SpO2 as integers; PI "%.2f" below 0.995, "%.1f" from there.
void dispVitalsText(bool link_alive, bool probe_known, uint8_t probe, bool vit_known,
                    uint32_t vit_age_ms, const DispVit &vit, DispVitalsText *out);

// The waveform from the link task to the interface: one producer, one
// consumer, no lock (head and tail each written by one side, counters that
// wrap freely; the length divides 256). Atomics with release / acquire: the
// two tasks may run on different cores (the current display used volatile).
// The current display grew it from a one-slot mailbox when repaints of more
// than 40 ms dropped samples; here it holds 1.28 s at 50 Hz.
class DispPpgFifo {
public:
  static constexpr size_t kLen = 64;

  // Producer. false = full: the sample is dropped and counted.
  bool push(uint8_t v);
  // Consumer. false = empty: *v untouched.
  bool pop(uint8_t *v);
  // Consumer: drops everything queued (the chart is cleared).
  void clear();
  uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
  uint8_t buf_[kLen] = {};
  std::atomic<uint8_t> head_{0};     // producer only
  std::atomic<uint8_t> tail_{0};     // consumer only
  std::atomic<uint32_t> dropped_{0}; // producer only
};
