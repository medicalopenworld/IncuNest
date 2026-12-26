#include "ppg_snapshot_plan.h"

#include <string.h>

#include "config/telemetry_keys.h"
#include "json_number_text.h"

uint16_t ppg_chunk_end(uint16_t next, uint16_t n, uint16_t chunk) {
  // En uint32_t: next + chunk puede pasar de 65535 y dar la vuelta.
  uint32_t const end = (uint32_t)next + chunk;
  return end < n ? (uint16_t)end : n;
}

uint64_t ppg_sample_ts_ms(uint64_t lastMs, uint16_t n, uint16_t i,
                          uint32_t stepMs) {
  return lastMs - (uint64_t)(n - 1 - i) * stepMs;
}

namespace {

// Text appended to a buffer that keeps room for its end; once a piece does
// not fit, nothing more is written and the whole is void.
struct ChunkText {
  char *out;
  size_t len;
  size_t used = 0;
  bool full = false;

  void raw(const char *s) {
    size_t const n = strlen(s);
    if (full || used + n >= len) {
      full = true;
      return;
    }
    memcpy(out + used, s, n);
    used += n;
  }
};

} // namespace

size_t ppg_chunk_to_json(char *out, size_t len, const float *samples,
                         uint16_t next, uint16_t n, uint64_t lastMs,
                         uint32_t stepMs, uint16_t *end) {
  uint16_t const last = ppg_chunk_end(next, n, PPG_SNAPSHOT_CHUNK_SAMPLES);
  if (end != nullptr) {
    *end = last;
  }
  if (out == nullptr || len == 0) {
    return 0;
  }
  ChunkText t{out, len};
  char number[32];
  t.raw("[");
  for (uint16_t i = next; i < last; i++) {
    t.raw(i == next ? "{\"ts\":" : ",{\"ts\":");
    // Neither number can fail today (20 and 17 characters at most): if one
    // ever does, the chunk is refused, not sent with a hole in it.
    if (jsonUnsignedText(ppg_sample_ts_ms(lastMs, n, i, stepMs), number,
                         sizeof(number)) == 0) {
      t.full = true;
    }
    t.raw(number);
    t.raw(",\"values\":{\"" PPG_SNAPSHOT_KEY "\":");
    // The sample goes as a double: that is how the library held every number.
    if (jsonDoubleText((double)samples[i], number, sizeof(number)) == 0) {
      t.full = true;
    }
    t.raw(number);
    t.raw("}}");
  }
  t.raw("]");
  if (t.full) {
    out[0] = '\0';
    return 0;
  }
  out[t.used] = '\0';
  return t.used;
}

bool ppg_elapsed(uint32_t now, uint32_t since, uint32_t interval) {
  return (uint32_t)(now - since) >= interval;
}

bool ppg_autocapture_due(const PpgAutoCapture *st, uint32_t now,
                         uint32_t intervalMs, uint32_t retryMs) {
  if (!st->everTried)
    return true;
  if (st->everStarted && !ppg_elapsed(now, st->lastStartMs, intervalMs))
    return false;
  return ppg_elapsed(now, st->lastTryMs, retryMs);
}

void ppg_autocapture_record(PpgAutoCapture *st, uint32_t now, bool started) {
  st->everTried = true;
  st->lastTryMs = now;
  if (started) {
    st->everStarted = true;
    st->lastStartMs = now;
  }
}
