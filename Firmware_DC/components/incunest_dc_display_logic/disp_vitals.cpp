#include "disp_vitals.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static_assert(256 % DispPpgFifo::kLen == 0,
              "kLen must divide 256: head and tail are free-running uint8_t");

namespace {

// Reads a decimal integer at *p up to ',' or the end; moves *p past it.
bool readInt(const char **p, long lo, long hi, long *out)
{
  char *end = nullptr;
  errno     = 0;
  const long v = strtol(*p, &end, 10);
  if (end == *p || errno != 0 || v < lo || v > hi) {
    return false;
  }
  if (*end != ',' && *end != '\0' && *end != '\r' && *end != '\n') {
    return false;
  }
  *p   = end;
  *out = v;
  return true;
}

bool skipComma(const char **p)
{
  if (**p != ',') {
    return false;
  }
  (*p)++;
  return true;
}

bool atEnd(const char *p)
{
  return *p == '\0' || *p == '\r' || *p == '\n';
}

} // namespace

bool dispParseVit(const char *line, DispVit *out)
{
  static const char kTag[] = "CTRL,VIT,";
  if (line == nullptr || out == nullptr || strncmp(line, kTag, sizeof(kTag) - 1) != 0) {
    return false;
  }
  const char *p = line + sizeof(kTag) - 1;
  long hr = 0, spo2 = 0;
  if (!readInt(&p, 0, 300, &hr) || !skipComma(&p) || !readInt(&p, 0, 100, &spo2)) {
    return false;
  }
  float pi = 0.0f; // older boards: two fields
  if (*p == ',') {
    p++;
    char *end = nullptr;
    pi        = strtof(p, &end); // "nan" too
    if (end == p) {
      return false;
    }
    if (!std::isnan(pi) && (pi < 0.0f || pi > 100.0f)) {
      return false;
    }
    if (*end != ',' && !atEnd(end)) {
      return false;
    }
  } else if (!atEnd(p)) {
    return false;
  }
  out->hr   = static_cast<uint16_t>(hr);
  out->spo2 = static_cast<uint8_t>(spo2);
  out->pi   = pi;
  return true;
}

bool dispParseProbe(const char *line, uint8_t *state)
{
  static const char kTag[] = "CTRL,PROBE,";
  if (line == nullptr || state == nullptr || strncmp(line, kTag, sizeof(kTag) - 1) != 0) {
    return false;
  }
  const char *p = line + sizeof(kTag) - 1;
  long v        = 0;
  if (!readInt(&p, 0, 255, &v) || !atEnd(p)) {
    return false;
  }
  *state = static_cast<uint8_t>(v);
  return true;
}

bool dispParsePpg(const char *line, uint8_t *sample)
{
  static const char kTag[] = "CTRL,PPG,";
  if (line == nullptr || sample == nullptr || strncmp(line, kTag, sizeof(kTag) - 1) != 0) {
    return false;
  }
  const char *p = line + sizeof(kTag) - 1;
  long v        = 0;
  if (!readInt(&p, 0, 255, &v) || !atEnd(p)) {
    return false;
  }
  *sample = static_cast<uint8_t>(v);
  return true;
}

bool dispProbeApplied(bool known, uint8_t state)
{
  return known && state == kDispProbeApplied;
}

void dispVitalsText(bool link_alive, bool probe_known, uint8_t probe, bool vit_known,
                    uint32_t vit_age_ms, const DispVit &vit, DispVitalsText *out)
{
  if (out == nullptr) {
    return;
  }
  out->show        = link_alive && dispProbeApplied(probe_known, probe);
  const bool fresh = out->show && vit_known && vit_age_ms <= kDispVitStaleMs;
  if (fresh && vit.hr > 0) {
    snprintf(out->pr, sizeof(out->pr), "%u", static_cast<unsigned>(vit.hr));
  } else {
    snprintf(out->pr, sizeof(out->pr), "--");
  }
  if (fresh && vit.spo2 > 0) {
    snprintf(out->spo2, sizeof(out->spo2), "%u", static_cast<unsigned>(vit.spo2));
  } else {
    snprintf(out->spo2, sizeof(out->spo2), "--");
  }
  if (fresh && vit.pi > 0.0f) { // false for NaN too
    snprintf(out->pi, sizeof(out->pi), vit.pi < 0.995f ? "%.2f" : "%.1f",
             static_cast<double>(vit.pi));
  } else {
    snprintf(out->pi, sizeof(out->pi), "--");
  }
}

bool DispPpgFifo::push(uint8_t v)
{
  const uint8_t head = head_.load(std::memory_order_relaxed);
  if (static_cast<uint8_t>(head - tail_.load(std::memory_order_acquire)) >= kLen) {
    dropped_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  buf_[head % kLen] = v;
  head_.store(static_cast<uint8_t>(head + 1), std::memory_order_release); // publish after the write
  return true;
}

bool DispPpgFifo::pop(uint8_t *v)
{
  const uint8_t tail = tail_.load(std::memory_order_relaxed);
  if (tail == head_.load(std::memory_order_acquire)) {
    return false;
  }
  *v = buf_[tail % kLen];
  tail_.store(static_cast<uint8_t>(tail + 1), std::memory_order_release); // free the slot after the read
  return true;
}

void DispPpgFifo::clear()
{
  tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
}
