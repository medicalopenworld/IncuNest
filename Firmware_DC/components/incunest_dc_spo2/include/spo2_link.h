/*
 * IncuNest-DC, pulse oximetry: what the motherBoard tells the display.
 *
 * Three lines, as in the current firmware (Firmware/PROTOCOL.md and
 * motherBoard/src/tasks/CommTask.cpp there):
 *
 *   CTRL,PROBE,<state>     the state of the probe, 0..4 (ProbeState of
 *                          incunest_afe4490). At once on every change and when
 *                          the display asks (HMI,UI_READY, HMI,REQ,STATE), and
 *                          every 2 s while the probe is not applied.
 *   CTRL,VIT,<hr>,<spo2>,<pi>
 *                          the display quantities of the library, once a
 *                          second, only with the probe applied. 0 and 0.00
 *                          mean "no value": the display draws dashes.
 *   CTRL,PPG,<0..255>      the waveform, one line for each new sample (50 a
 *                          second), only with the probe applied.
 *
 * No alarm of SpO2 or of pulse rate, as today (decision of Alex, 2026-12-13).
 * Nothing here decides whether a value is shown: the library does (its
 * *_disp quantities are a number or NaN) and this only carries it.
 *
 * Pure logic: no hardware, no RTOS, no type of the library.
 */
#pragma once

#include <cstdint>

// ProbeState of incunest_afe4490, as it travels in CTRL,PROBE.
inline constexpr uint8_t kSpo2ProbeDisconnected = 0; // also: the AFE delivers no samples
inline constexpr uint8_t kSpo2ProbeApplied      = 2;

// While the probe is not applied its state is repeated this often.
inline constexpr uint32_t kSpo2ProbeRepeatMs = 2000;

// One reading of the pulse oximeter: what the link needs of a sample of the
// library. NaN in a quantity means "no value".
struct Spo2Reading {
  uint8_t probe;   // 0..4
  float ppg_disp;  // waveform for a screen, [-1, +1]
  float hr_disp;   // pulse rate to show, bpm
  float spo2_disp; // SpO2 to show, %
  float pi_disp;   // perfusion index to show, %
};

// What stands in for a reading when there is none (no sample yet, or the AFE
// stalled): probe disconnected and every quantity without value.
Spo2Reading spo2NoReading(void);

// The waveform on the wire: 128 + ppg_disp x 127, so 128 is the baseline and
// -1 / +1 land on 1 / 255. A value that is not finite gives the baseline.
uint8_t spo2PpgByte(float ppg_disp);

struct Spo2LinkCounters {
  uint32_t probe_lines;
  uint32_t vit_lines;
  uint32_t ppg_lines;
};

class Spo2Link {
public:
  using SendFn = void (*)(const char *line); // one whole line, '\n' included

  explicit Spo2Link(SendFn send);

  // The display has just started or asks for the state again: the state of
  // the probe goes out on the next poll(), changed or not. Without it a
  // display that starts with the probe already on the patient never hears of
  // it (the state is not repeated while applied).
  void requestProbe(void);

  // Every turn of the loop of the link. `seq` is one more for every sample
  // published; the same number means the same sample.
  void poll(const Spo2Reading &r, uint32_t seq, uint32_t nowMs);

  // Once a second: the vitals with the probe applied, the repeat of the state
  // of the probe without it.
  void second(const Spo2Reading &r, uint32_t nowMs);

  const Spo2LinkCounters &counters(void) const { return counters_; }

private:
  void sendProbe(uint8_t state, uint32_t nowMs);

  SendFn send_;
  bool probe_requested_   = false;
  bool probe_sent_        = false; // no CTRL,PROBE has gone out yet
  uint8_t prev_probe_     = kSpo2ProbeDisconnected;
  uint32_t last_probe_ms_ = 0;
  bool has_seq_           = false;
  uint32_t last_seq_      = 0;
  Spo2LinkCounters counters_ = {};
};
