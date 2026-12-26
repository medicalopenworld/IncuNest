/*
 * Journal of the 24 h trend of the display (/trend.jnl): records that EXTEND
 * the /trend.bin snapshot without rewriting it. Pure logic on buffers provided
 * by the caller; the file system access belongs to the persistence glue of
 * the display.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_journal.h), stage D7b. The
 * record format is byte-identical to the current display: the same /trend.jnl
 * is readable by both firmwares.
 */
#pragma once
// Why it exists: rewriting the snapshot (~50 KB, 13 blocks) every 5 min
// stopped the flash cache 13 times in a row and the RGB panel shook for ~1 s
// (LCD screen drift). With the journal, each dump APPENDS the new slots (a
// few hundred records at most, one single write) and the snapshot is only
// rewritten on compaction (journal full, ~24 h) or when what is stored no
// longer fits (time change, failure, no snapshot).
//
// Record of 24 B, explicit little-endian, byte by byte:
//   off size field
//     0   1  kind: 1 = sample, 2 = alarm edge
//     1   1  alarm id            (edge; 0 in a sample)
//     2   1  priority            (edge; 0 in a sample)
//     3   1  1 = raise, 0 = clear (edge; 0 in a sample)
//     4   4  u32 epoch = slot * 10 (UTC s of the start of the slot)
//     8  12  six int16 series    (sample; 0 in an edge)
//    20   4  CRC-32/IEEE of bytes 0..19
//
// A record with an invalid CRC or kind CUTS the journal: what follows it is
// ignored (a journal with holes is never applied).

#include "disp_trend_events.h"
#include "disp_trend_store.h"
#include "disp_trend_types.h"

constexpr size_t TREND_JNL_REC_BYTES = 24;
// Compaction: with this number of records in the journal (~24 h of 10 s slots,
// ~207 KB) the next dump rewrites the snapshot and empties it.
constexpr int TREND_JNL_MAX_RECORDS = TREND_CAPACITY;
// An append larger than this (e.g. after hours without being able to write
// because of alarms) is no longer "a small write": a full snapshot is done.
// 30 min of 10 s slots are 180 records, plus the edges: it fits in two LittleFS
// blocks.
constexpr int TREND_JNL_APPEND_MAX_RECORDS = 340;  // 340 * 24 = 8160 B < 8 KB

// Records that would be needed to append the slots (afterSlot, lastSlot] and
// the edges with slot > afterSlot.
int trend_jnl_pending_records(const TrendStore *s, const TrendEvents *e,
                              int64_t afterSlot);

// Writes those records into `out` (samples first, then edges, both in
// chronological order). Returns the bytes written, or 0 if there is nothing,
// it does not fit in `cap` or some slot cannot be represented as a u32 epoch.
size_t trend_jnl_build(const TrendStore *s, const TrendEvents *e, int64_t afterSlot,
                       uint8_t *out, size_t cap);

// Slot of the LAST valid sample of the journal, searching from the end (a
// broken final record is skipped). false if there is none.
bool trend_jnl_last_sample_slot(const uint8_t *buf, size_t len, int64_t *slot);

// Application spread over passes on a ring and some events that already
// contain the snapshot. `baseSlot` = last slot of the snapshot: only the LATER
// edges go in (the earlier ones are already in it; a journal that survived a
// compaction does not duplicate them). The samples with slot <= lastSlot of
// the ring are ignored for the same reason.
struct TrendJnlApply {
  TrendStore *s;
  TrendEvents *e;
  const uint8_t *buf;
  size_t len;
  size_t off;
  int64_t baseSlot;
  int applied;   // valid records gone through
  bool broken;   // an invalid record was found (the rest was ignored)
};

void trend_jnl_apply_begin(TrendJnlApply *a, TrendStore *s, TrendEvents *e,
                           const uint8_t *buf, size_t len, int64_t baseSlot);
// Goes through at most `maxRecords`. MORE while some remain; DONE at the end
// (or on cutting at an invalid record: see `broken`).
TrendJobStatus trend_jnl_apply_step(TrendJnlApply *a, int maxRecords);
