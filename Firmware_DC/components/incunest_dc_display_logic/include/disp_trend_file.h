/*
 * File format of the 24 h trend of the display (/trend.bin) and restore
 * aligned by epoch. Pure logic: it works on buffers provided by the caller;
 * the file system access belongs to the persistence glue of the display.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_file.h), stage D7b. The format
 * is byte-identical to the current display: the same /trend.bin is readable by
 * both firmwares.
 */
#pragma once
// Explicit little-endian, byte by byte: no packed struct, so that host and
// ESP32 agree without assumptions about alignment or endianness.
//
//  off  size  field
//    0    4   magic "ITRN"
//    4    2   version = 1
//    6    2   headerSize = 32
//    8    4   slotSeconds = 10
//   12    4   count          (slots stored)
//   16    4   lastEpoch      (UTC s of the start of the last slot = lastSlot*10)
//   20    2   series = 6
//   22    2   eventCount
//   24    4   payloadCrc32   (CRC-32/IEEE of everything after the header)
//   28    4   headerCrc32    (CRC-32/IEEE of bytes 0..27)
//   32  6*count*2  planar int16 LE series, from the oldest to the most recent
//    .  eventCount*8  { u32 epoch, u8 id, u8 priority, u8 raise(1)/clear(0), u8 0 }
//
// A version, length or CRC that does not match makes the whole file be
// ignored: it is never restored halfway.

#include "disp_trend_events.h"
#include "disp_trend_store.h"
#include "disp_trend_types.h"

constexpr size_t TREND_FILE_HEADER_BYTES = 32;
constexpr size_t TREND_FILE_EVENT_BYTES = 8;
constexpr uint16_t TREND_FILE_VERSION = 1;

// Maximum size of a file for a ring of `capacity` slots.
size_t trend_file_max_bytes(int capacity);

// CRC-32/IEEE (reflected poly 0xEDB88320, init/xorout 0xFFFFFFFF).
uint32_t trend_crc32(const uint8_t *data, size_t len);

// Serializes the ring and the events that fall inside its range. Returns the
// bytes written, or 0 if there is nothing to save (empty ring), it does not fit
// in `cap`, or the slot cannot be represented as a u32 epoch (negative /
// > 2106): the dump is only done with the clock synced.
size_t trend_file_serialize(const TrendStore *s, const TrendEvents *e,
                            uint8_t *out, size_t cap);

enum TrendFileStatus : int {
  TREND_FILE_OK = 0,
  TREND_FILE_BAD_LENGTH,   // shorter than the header, or a size that does not match
  TREND_FILE_BAD_MAGIC,
  TREND_FILE_BAD_HEADER,   // absurd headerSize/slotSeconds/series/count/eventCount
  TREND_FILE_BAD_VERSION,
  TREND_FILE_BAD_CRC,      // of the header or of the payload
};

struct TrendFileInfo {
  int count;
  int64_t lastSlot;   // lastEpoch / 10
  int eventCount;
};

// Validates the header, the exact length and both CRCs. Modifies nothing.
TrendFileStatus trend_file_validate(const uint8_t *buf, size_t len,
                                    TrendFileInfo *info);

enum TrendRestoreResult : int {
  TREND_RESTORE_OK = 0,
  TREND_RESTORE_INVALID,  // validation failed: nothing changes
  TREND_RESTORE_FUTURE,   // last slot later than nowSlot+1: wrong clock, nothing changes
  TREND_RESTORE_STALE,    // the file no longer falls in the ring: nothing changes
};

// Restores the file PUTTING IT BEFORE what is already recorded:
//  - it aligns by the epoch slot of its last sample;
//  - the gap between it and the first live sample stays "no data";
//  - where they overlap, the live samples win;
//  - what does not fit in the ring is dropped from the old side;
//  - the events of the file with a slot inside the restored range and earlier
//    than the first live event are put before the live ones.
// `restoredSlots` (optional) receives how many slots of the file were taken in.
TrendRestoreResult trend_file_restore(const uint8_t *buf, size_t len,
                                      int64_t nowSlot, TrendStore *s,
                                      TrendEvents *e, int *restoredSlots);

// ---------------------------------------------------------------------------
// JOBS SPREAD OVER PASSES
//
// The dump and the restore cannot be done in a single pass of the UI loop:
// reading/writing 51 840 values and going through the buffer twice for the CRC
// are tens of ms in a row without serving the refresh or the alarm sound. Here
// the same work is spread in bounded slices with incremental state; each call
// to *_step() does ONE slice.

// Incremental CRC-32: start with TREND_CRC_INIT, keep calling update() and
// close with final(). trend_crc32() is init + update + final.
constexpr uint32_t TREND_CRC_INIT = 0xFFFFFFFFu;
uint32_t trend_crc32_update(uint32_t state, const uint8_t *data, size_t len);
uint32_t trend_crc32_final(uint32_t state);

// Size of a slice. 4096 int16 values = 8 KB of buffer; 16 KB of CRC.
constexpr int TREND_SER_VALUES_PER_STEP = 4096;
constexpr size_t TREND_CRC_BYTES_PER_STEP = 16384;
constexpr int TREND_APPLY_SLOTS_PER_STEP = 4096;

// Serializer in slices. It writes the whole file into `out`. The events are
// copied in begin() (they are <= 512 B) and the series, the CRC and the header,
// in slices. If the ring changes between slices (new sample, shift, clear...)
// step() returns TREND_JOB_RESTART: begin() must be called again.
struct TrendSerializer {
  const TrendStore *s;
  uint8_t *out;
  size_t total;
  uint32_t gen;
  int64_t first, last;
  int count;
  int stage;      // 0 series, 1 crc, 2 done
  int ser, idx;   // cursor of the series
  size_t crcOff;
  uint32_t crc;
};

// false if there is nothing to save, it does not fit in `cap` or the slots are
// not epoch (same rules as trend_file_serialize).
bool trend_ser_begin(TrendSerializer *z, const TrendStore *s, const TrendEvents *e,
                     uint8_t *out, size_t cap);
TrendJobStatus trend_ser_step(TrendSerializer *z);
size_t trend_ser_size(const TrendSerializer *z);

// Restore in slices: it validates the header, goes through the CRC of the
// payload in slices, plans and writes the block in slices (trend_prepend_*)
// and, at the end, the events. Same result as trend_file_restore.
struct TrendRestoreJob {
  const uint8_t *buf;
  size_t len;
  int64_t nowSlot;
  TrendStore *s;
  TrendEvents *e;
  TrendFileInfo info;
  int stage;      // 0 header, 1 crc, 2 plan, 3 apply, 4 events, 5 done
  size_t crcOff;
  uint32_t crc;
  TrendPrependJob pj;
  int retries;
  int restored;
  int64_t oldestIncluded;
  TrendRestoreResult result;
};

void trend_restore_begin(TrendRestoreJob *r, const uint8_t *buf, size_t len,
                         int64_t nowSlot, TrendStore *s, TrendEvents *e);
// MORE while passes remain; DONE when result/restored are already valid.
TrendJobStatus trend_restore_step(TrendRestoreJob *r);
