/*
 * Pure decisions of the 24 h trend of the display: which setpoints govern
 * something, which pixel a slot falls on and how an alarm mark is classified.
 * No LVGL.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_policy.h), stage D7; the dump
 * and I/O policy, stage D7b.
 */
#pragma once

#include "disp_trend_types.h"

// Which setpoints it makes sense to record, according to the ECHO of the
// board (CTRL,STATE: actuation and controlMode). A setpoint that governs
// nothing is stored as "no data": drawing a setpoint line with the control
// off would suggest a target the device is not pursuing.
struct TrendSetpointValidity {
  bool air;
  bool skin;
  bool hum;
};

// actuation: ActuationMode (0 off, 1 temperature, 2 humidity, 3 both).
// airMode:   true = air control, false = skin control (CONTROL_AIR).
// A value of actuation out of range validates no setpoint.
TrendSetpointValidity trend_setpoint_validity(int actuation, bool airMode);

// Column (0..widthPx-1) of the data area of a chart whose X axis covers
// `totalSlots` slots from `startSlot`. -1 if the slot falls outside the
// window or the parameters are not valid.
int trend_slot_to_px(int64_t slot, int64_t startSlot, int64_t totalSlots,
                     int widthPx);

// Visual class of an alarm mark. An unknown priority is treated as HIGH: when
// in doubt, the most severe mark.
enum TrendMarkKind : int {
  TREND_MARK_HIGH = 0,
  TREND_MARK_MEDIUM = 1,
  TREND_MARK_LOW = 2,
  TREND_MARK_CLEARED = 3,
};
TrendMarkKind trend_mark_kind(uint8_t priority, bool raised);

// ---- Dump policy (persistence, stage D7b) -----------------------------------
// Every 30 min if new samples came in, and on entering the lock with a minimum
// spacing of 20 min from the previous dump: the auto-lock fires after every
// interaction (20 s) and without a floor every touch would be a dump. Every
// flash write stops the PSRAM cache and shifts the image of the panel for an
// instant (the re-arm puts it back): with 5 min a jerk was seen every 5 min.
// In exchange, a power cut loses up to 30 min of trend (decision of the
// product owner for the current display, 2026-10-26).
constexpr uint32_t TREND_DUMP_PERIOD_MS = 30u * 60u * 1000u;
constexpr uint32_t TREND_DUMP_LOCK_MIN_MS = 20u * 60u * 1000u;
// The dump is written in chunks: one per pass of the loop and no more than one
// every TREND_CHUNK_GAP_MS. 4 KB = one LittleFS block = one erase (~45 ms with
// the flash cache stopped): in chunks, the refresh breathes between them.
constexpr size_t TREND_CHUNK_BYTES = 4096;
constexpr uint32_t TREND_CHUNK_GAP_MS = 50;

struct TrendDumpState {
  uint32_t lastDumpMs;      // last dump (or the start, or the last failure)
  int64_t lastDumpedSlot;   // last slot included in the last good dump
  bool haveDumped;          // false until the first good dump
};

// `nowMs` is the start instant of the service: the first dump comes a full
// period later, not at the first instant.
void trend_dump_init(TrendDumpState *d, uint32_t nowMs);

// true if a dump must be started. Never without a synced clock (the slots
// would be monotonic, not epoch) nor without samples, nor if the last slot is
// the one already saved. The millisecond arithmetic is safe across the
// wraparound of the millisecond counter (49 days).
bool trend_dump_due(const TrendDumpState *d, bool clockSynced, bool haveSamples,
                    int64_t newestSlot, uint32_t nowMs, bool lockEntered);

// Dump finished well: records slot and time.
void trend_dump_done(TrendDumpState *d, uint32_t nowMs, int64_t newestSlot);

// Dump failed: it is retried after a FULL period, never in a loop, and no slot
// is taken as saved.
void trend_dump_failed(TrendDumpState *d, uint32_t nowMs);

// true if the next chunk may be written already.
bool trend_chunk_due(uint32_t nowMs, uint32_t lastChunkMs);

// ---- I/O only with the house in order ---------------------------------------
// A dump, a restore or the deferred format of the partition is neither started
// nor continued while there is an active alarm (of any priority) or the link
// with the board is down: a flash write stops the cache and can delay the
// refresh, the sound of the alarm or the reading of the UART. A half-done
// dump is aborted cleanly (the .tmp is discarded).
bool trend_io_allowed(bool anyAlarmActive, bool boardLinkLost);

// ---- File rejected because of the clock -------------------------------------
// If the restore rejects a file as FUTURE or STALE it may be that the clock was
// wrong. The dump does not overwrite it until the clock is corrected (the
// single retry) or this grace passes: a really old file must not leave the
// persistence blocked forever.
constexpr uint32_t TREND_REJECT_GRACE_MS = 30u * 60u * 1000u;
bool trend_dump_blocked_by_rejected_file(bool rejectedPending, uint32_t rejectedAtMs,
                                         uint32_t nowMs);
