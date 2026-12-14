/*
 * Baby profiles, kept: step C2 of E1.2.
 *
 * The same data, in the same places and with the same layout as
 * Firmware/motherBoard/src/modules/baby_profile/baby_profile_store.cpp, so a
 * unit keeps its babies when it changes firmware, in either direction:
 *   - NVS, namespace "mb_baby": "nextSeq" and "activeSeq" (u32) and one blob
 *     of sizeof(BabyProfile) per active slot, "slot0".."slot2" (a free slot
 *     has no key);
 *   - files: "/baby_history.log" (8-byte header, then records of
 *     BABY_HISTORY_RECORD_SIZE, circular), "/weight_active/<seq>.bin" and
 *     "/weight_archive/<seq>.bin" (8-byte header, then points of
 *     BABY_WEIGHT_POINT_SIZE, circular).
 * Every decision (which slot, what to evict, when a weight is a repeat, how
 * to thin a curve) is in baby_profile_core.h; this class only carries them
 * out on a KvStore and a BabyFs.
 *
 * No locking: one task owns the store (the communication task).
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "modules/baby_profile/baby_cloud.h"
#include "baby_fs.h"
#include "modules/baby_profile/baby_profile_core.h"
#include "kv_store.h"

// What went wrong or was dropped, since start-up. The current firmware only
// logs these; here the board shows them on the bench and logs each change.
struct BabyStoreStats {
  uint32_t kv_errors;        // a write to NVS that failed
  uint32_t fs_errors;        // a file that could not be opened, read or written
  uint32_t slots_reset;      // a stored slot of another size, started empty
  uint32_t history_resets;   // an audit log of another layout, dropped
  uint32_t archived;         // profiles moved to the history
  uint32_t budget_evictions; // oldest archived weight curve deleted to make room
  uint32_t cloud_dropped;    // event dropped: the queue was full
  uint32_t bad_headers;      // a file header out of range: the file is not used
  uint32_t repaired;         // a profile left half archived by a reset, put back
};

class BabyStore {
public:
  // Unix time in seconds; 0 while the clock has never been set.
  using NowFn = uint32_t (*)();

  BabyStore(KvStore &kv, BabyFs &fs, NowFn now);

  // Loads the slots and the counters, drops an audit log of another layout
  // and rebuilds the index of archived weight curves from the directory.
  // The filesystem must be mounted before (or its files are simply not found).
  void init();

  // ---- Active slots ----
  void getSlots(BabyProfile out[BABY_ACTIVE_SLOTS]) const;
  const BabyProfile *findBySeq(uint32_t seq) const;

  // A new profile (the name is cut and its commas dropped). With every slot in
  // use, the oldest one that is not the baby in charge goes to the history
  // first. Returns its seq, 0 when it is refused.
  uint32_t createProfile(const char *name, uint8_t gestWeeks);
  // grams == 0 (SKIP) changes nothing. false for an unknown seq.
  bool recordWeight(uint32_t seq, uint16_t grams);
  bool recordKangaroo(uint32_t seq);
  bool setSex(uint32_t seq, uint8_t sex);
  bool addPhototherapyMinutes(uint32_t seq, uint32_t minutes);
  bool addThermoMinutes(uint32_t seq, uint32_t minutes);
  bool addHumidityMinutes(uint32_t seq, uint32_t minutes);
  // Stamps the end of the stay, moves the profile to the history and frees
  // its slot. false for an unknown seq.
  bool discharge(uint32_t seq, uint8_t outcome, uint8_t cause);

  // ---- The baby in charge ----
  uint32_t activeSeq() const { return activeSeq_; }
  void setActiveSeq(uint32_t seq); // 0 clears

  // false when the admission date or the current time is not known.
  bool deriveAgeDays(uint32_t seq, uint16_t *ageDays) const;

  // ---- Reading the history ----
  // Valid records, the last archived first, by pages. Returns how many were
  // written to out; *totalCount gets the count of valid records.
  uint32_t readHistoryPage(uint32_t page, uint32_t pageSize, BabyProfile *out, uint32_t *totalCount);
  // Up to maxOut points (BABY_WEIGHT_HISTORY_MAX_OUT at most) of the curve of
  // seq, thinned, with the day counted from the admission when it is known.
  uint32_t readWeightHistory(uint32_t seq, BabyWeightPoint *out, uint32_t maxOut);

  // Wipes every baby: slots, counters, audit log and weight curves. Nothing
  // else of the unit is touched. Returns the number of files removed.
  int wipeAll();

  // ---- Events for the cloud (sent from stage E1.3 on) ----
  bool peekCloudEvent(BabyCloudEvent *out) const;
  void popCloudEvent();
  bool attributesDirty() const { return attributesDirty_; }
  void clearAttributesDirty() { attributesDirty_ = false; }
  // The baby being treated: the one in charge, else the newest slot, else nullptr.
  const BabyProfile *currentOccupant() const;
  // Babies admitted by this unit in its whole life (nextSeq - 1).
  uint32_t totalRegistered() const { return nextSeq_ > 0 ? nextSeq_ - 1 : 0; }
  // As currentOccupant(), and after a discharge the record that just left.
  const BabyProfile *telemetryProfile() const;
  bool telemetryDirty() const { return telemetryDirty_; }
  void clearTelemetryDirty() { telemetryDirty_ = false; }

  uint32_t nowEpoch() const { return now_(); }

  // ---- For the bench ----
  const BabyStoreStats &stats() const { return stats_; }
  uint32_t nextSeq() const { return nextSeq_; }
  int archivedCurves() const { return archiveCount_; }
  uint32_t archivedBytes() const { return baby_archive_total_bytes(archive_, archiveCount_); }

private:
  struct FileHeader {
    uint32_t writeIndex;
    uint32_t count;
  };
  static constexpr int kArchiveMax     = 128;
  static constexpr int kCloudQueueCap  = 8;
  static constexpr int kWipeBatch      = 16;
  static constexpr size_t kWipeNameLen = 40;

  void persistSlot(int i);
  void kvCheck(KvStatus s);
  bool readHeader(int f, FileHeader *h);
  void writeHeader(int f, const FileHeader &h);
  void closeFile(int f);
  void archiveIndexRebuild();
  void repairInterruptedArchive();
  uint32_t newestHistorySeq(bool *valid = nullptr);
  static bool headerValid(const FileHeader &h, uint32_t cap);
  void archiveIndexRemove(uint32_t seq);
  int historyOpen();
  void historyTombstone(uint32_t seq);
  void evictOldestArchived(bool keep_record);
  void historyAppend(const BabyProfile *p);
  void historyResetIfIncompatible();
  void weightAppend(uint32_t seq, uint32_t timestamp, uint16_t grams);
  void archiveProfile(int slotIdx);
  int wipeDir(const char *dir);
  bool addTherapyMinutes(uint32_t seq, uint32_t minutes, uint32_t BabyProfile::*field);
  void cloudPush(uint8_t type, const BabyProfile *p, uint16_t grams);
  static bool archiveVisit(void *ctx, const char *name, uint32_t bytes);
  static bool wipeVisit(void *ctx, const char *name, uint32_t bytes);

  KvStore &kv_;
  BabyFs &fs_;
  NowFn now_;

  BabyProfile slots_[BABY_ACTIVE_SLOTS];
  uint32_t nextSeq_   = 1;
  uint32_t activeSeq_ = 0;
  bool telemetryDirty_ = false;
  // The record of a discharge, kept for telemetry after its slot is freed.
  BabyProfile telemetryProfile_;
  bool telemetryHasSnapshot_ = false;
  // Sizes of the archived weight curves, rebuilt from the directory at init.
  ArchiveEntry archive_[kArchiveMax];
  int archiveCount_ = 0;

  BabyCloudEvent cloudQueue_[kCloudQueueCap];
  int cloudHead_        = 0; // next to read
  int cloudCount_       = 0;
  bool attributesDirty_ = true; // published once after start-up

  // Names of one batch of wipeDir(): too large for the stack of the task.
  char wipeNames_[kWipeBatch][kWipeNameLen];
  int wipeNameCount_ = 0;

  BabyStoreStats stats_ = {};
};
