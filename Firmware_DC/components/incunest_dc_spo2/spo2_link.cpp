/*
 * IncuNest-DC, pulse oximetry: what the motherBoard tells the display. See
 * spo2_link.h.
 */
#include "spo2_link.h"

#include <cmath>
#include <cstdio>

#include "modules/util/vitals_out.h"

Spo2Reading spo2NoReading(void)
{
  Spo2Reading r = {};
  r.probe     = kSpo2ProbeDisconnected;
  r.ppg_disp  = NAN;
  r.hr_disp   = NAN;
  r.spo2_disp = NAN;
  r.pi_disp   = NAN;
  return r;
}

uint8_t spo2PpgByte(float ppg_disp)
{
  // |ppg_disp| <= 1 by the contract of the library: the limits are a guard,
  // not a clipping. Limited before the conversion, so that no value, however
  // wrong, reaches lroundf() out of the range of a long.
  if (!std::isfinite(ppg_disp)) {
    return 128;
  }
  float x = ppg_disp;
  if (x > 2.0f) {
    x = 2.0f;
  } else if (x < -2.0f) {
    x = -2.0f;
  }
  long scaled = 128L + lroundf(x * 127.0f);
  if (scaled < 0L) {
    scaled = 0L;
  } else if (scaled > 255L) {
    scaled = 255L;
  }
  return static_cast<uint8_t>(scaled);
}

Spo2Link::Spo2Link(SendFn send) : send_(send) {}

void Spo2Link::requestProbe(void)
{
  probe_requested_ = true;
}

void Spo2Link::sendProbe(uint8_t state, uint32_t nowMs)
{
  char line[20];
  snprintf(line, sizeof(line), "CTRL,PROBE,%u\n", static_cast<unsigned>(state));
  send_(line);
  counters_.probe_lines++;
  probe_sent_    = true;
  last_probe_ms_ = nowMs;
}

void Spo2Link::poll(const Spo2Reading &r, uint32_t seq, uint32_t nowMs)
{
  // The state of the probe changed, or the display asks: now, whatever the
  // state. The library already debounces the state (0.2 s), so this cannot
  // flood the link. The 2 s of the repeat count from this line.
  if (r.probe != prev_probe_ || probe_requested_) {
    probe_requested_ = false;
    sendProbe(r.probe, nowMs);
  }
  prev_probe_ = r.probe;

  // One line of waveform for each new sample, told by its sequence number: a
  // timer of its own would slide against the 20 ms of the samples and send
  // one twice or skip one. Not gated on the SpO2 being valid: the waveform is
  // good about a second after the probe is applied, the SpO2 takes much
  // longer.
  if (!has_seq_ || seq != last_seq_) {
    has_seq_  = true;
    last_seq_ = seq;
    if (r.probe == kSpo2ProbeApplied) {
      char line[16];
      snprintf(line, sizeof(line), "CTRL,PPG,%u\n", static_cast<unsigned>(spo2PpgByte(r.ppg_disp)));
      send_(line);
      counters_.ppg_lines++;
    }
  }
}

void Spo2Link::second(const Spo2Reading &r, uint32_t nowMs)
{
  if (r.probe != kSpo2ProbeApplied) {
    // Not on the patient: the state every 2 s, no vitals. The difference is
    // taken on the 32-bit clock, so it survives its roll-over.
    if (!probe_sent_ || static_cast<uint32_t>(nowMs - last_probe_ms_) >= kSpo2ProbeRepeatMs) {
      sendProbe(r.probe, nowMs);
    }
    return;
  }
  // Applied: the display quantities of the library as they are. Nothing here
  // looks at a quality index: spo2_sqi is not a validity flag (it is 0 with a
  // valid SpO2 at low perfusion).
  char line[32];
  snprintf(line, sizeof(line), "CTRL,VIT,%u,%u,%.2f\n", static_cast<unsigned>(vitals_hr_bpm(r.hr_disp)),
           static_cast<unsigned>(vitals_spo2_pct(r.spo2_disp)),
           static_cast<double>(vitals_pi_pct(r.pi_disp)));
  send_(line);
  counters_.vit_lines++;
}
