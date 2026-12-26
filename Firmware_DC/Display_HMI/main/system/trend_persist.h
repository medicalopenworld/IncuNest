/*
 * Persistence of the 24 h trend of the display in LittleFS: a single restore
 * once the clock is known, and a periodic dump spread over passes. Glue with
 * real I/O (disp_fs + PSRAM): what can be checked on the host lives in
 * disp_trend_file.*, disp_trend_journal.* and disp_trend_policy.*; this is
 * checked by building and on the bench.
 *
 * Ported from Firmware/Display_HMI/src/modules/trend/trend_persist.h/.cpp of
 * the current display, stage D7b. Same files (/trend.bin, /trend.jnl) and the
 * same byte format: a display keeps its trend going from one firmware to the
 * other, as long as the owner check below lets it.
 *
 * Unlike the current display (DIF-145: the trend is emptied when another baby
 * takes charge):
 *  - when the trend is emptied for a change of baby, any dump or restore in
 *    progress is abandoned and the files are removed, so a later restart
 *    cannot bring back the curves of the previous baby;
 *  - beside the files lives /trend.who (the activeSeq of the baby the trend
 *    belongs to, with a CRC), written after every snapshot (and after a
 *    journal append if it is not already on disk with that value). The files
 *    are restored ONLY if the first current state after the start has the
 *    same activeSeq (0, nobody, counts as a value too); otherwise they are
 *    removed and the trend starts empty. Files without /trend.who (written by
 *    the current display firmware) are therefore never restored.
 *
 * Everything runs in the user-interface task, OUTSIDE the LVGL lock: it is
 * flash I/O. Only TrendPersist_Status() and TrendPersist_BenchDump() may be
 * called from another task.
 */
#pragma once

#include <stdint.h>

#include "disp_trend_model.h"

// What the persistence needs from the trend view, published by
// TrendDialog_Refresh (same task, so no lock).
struct TrendPersistInput {
  TrendModel *model;   // nullptr: no PSRAM block, nothing to do
  // trend_io_allowed(any alarm present or latched, no current state of the
  // board): with false nothing is started nor continued.
  bool io_allowed;
  // A current state of the board has been seen since the start, and the
  // activeSeq it carried: the owner the files on disk must match.
  bool state_seen;
  uint32_t first_seq;
  // The baby the content of the model belongs to (0: nobody): the last
  // activeSeq other than 0 seen in a current state since the start.
  uint32_t owner;
};

// One pass of the service; call it on every pass of the UI loop, outside the
// lock. With the clock known (epoch slots) and a current state seen:
//   1. the first time, checks /trend.who against `first_seq` and restores
//      /trend.bin + /trend.jnl PUTTING THEM BEFORE the model, in slices (4 kB
//      of reading per pass; merge with the journal, CRC and writing to the
//      ring in slices); on a mismatch it removes the files instead;
//   2. when due (every 30 min, or on lock entry with >= 20 min since the
//      last), APPENDS the new slots to /trend.jnl in one single write of
//      < 8 kB. Only if that does not do (no snapshot, slots relabelled by the
//      time, journal full after ~24 h, failure) it serializes a snapshot of
//      the ring into a PSRAM buffer IN SLICES and, in the following passes,
//      writes it in chunks of 4 kB, one per pass and no closer than 50 ms,
//      into a temporary file renamed at the end (atomic); then it removes the
//      journal.
// Each call does at most ONE slice.
// `mono_ms` = esp_timer in ms (the base the model clock derives slots from);
// `now_ms` = the timing base of the dump (esp_timer ms truncated to 32 bits).
// Returns true if the model changed (restore): the caller must redraw the
// view, under the LVGL lock, on the next pass.
bool TrendPersist_Service(const TrendPersistInput &in, int64_t mono_ms, uint32_t now_ms);

// Asks for a dump as soon as the policy allows it (lock entry). Only raises a
// flag: safe from the UI task with the LVGL lock held.
void TrendPersist_RequestDumpOnLock(void);

// The trend was emptied because another baby took charge (DIF-145): any dump
// or restore in progress is abandoned and the files are removed on the next
// pass with I/O allowed. Only raises a flag: safe under the LVGL lock.
void TrendPersist_NoteBabyChange(void);

// ---- Bench (any task) -------------------------------------------------------

enum class TrendPersistLast : uint8_t {
  None,      // no dump yet
  Append,    // journal append
  Snapshot,  // full snapshot
  Failed,
  Aborted,   // I/O no longer allowed halfway
  Abandoned, // a change of baby halfway
};

struct TrendPersistStatus {
  const char *phase;        // state of the machine ("idle", "restore_read"...)
  uint8_t fs_state;         // DispFsState as a number
  bool fs_info;             // total/used are known
  uint32_t fs_total;        // bytes, refreshed after mount and after every write
  uint32_t fs_used;
  bool io_allowed;          // as of the last pass
  bool restore_done;        // the single restore was resolved (whatever its outcome)
  bool restored;            // ... and it brought data back
  int32_t restored_slots;
  int32_t restored_events;
  uint32_t dumps;           // good dumps (appends + snapshots)
  uint32_t appends;
  uint32_t snapshots;
  uint32_t failures;
  uint32_t aborts;          // aborted for I/O no longer allowed or a baby change
  TrendPersistLast last;
  uint32_t last_bytes;      // bytes of the last good dump
  uint32_t last_ms;         // and how long it took, from the first slice
  int32_t jnl_records;
  uint32_t baby_purges;     // files removed because another baby took charge
  uint32_t owner_purges;    // files removed at start: /trend.who did not match
  bool purge_pending;
  bool rejected_pending;    // a FUTURE/STALE file the dump must not overwrite yet
};
void TrendPersist_Status(TrendPersistStatus *out);
const char *TrendPersist_LastName(TrendPersistLast last);

// "trenddump [full]": a dump at the next pass, without waiting for the
// period (an append when possible; "full" forces a snapshot). false if the
// I/O is not allowed right now, the restore is not resolved yet (no clock or
// no current state), a removal is pending or a rejected file waits for its
// grace. With no samples in the model it does nothing.
bool TrendPersist_BenchDump(bool full);
