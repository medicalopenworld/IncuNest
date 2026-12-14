#include "baby_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// NVS: same namespace, keys and types as the current firmware.
const char NS_BABY[]        = "mb_baby";
const char KEY_NEXT_SEQ[]   = "nextSeq";
const char KEY_ACTIVE_SEQ[] = "activeSeq";
const char *const SLOT_KEYS[BABY_ACTIVE_SLOTS] = {"slot0", "slot1", "slot2"};

const char HISTORY_PATH[]       = "/baby_history.log";
const char WEIGHT_ACTIVE_DIR[]  = "/weight_active";
const char WEIGHT_ARCHIVE_DIR[] = "/weight_archive";

constexpr size_t kPathMax = 48;

void weightPath(char *out, const char *dir, uint32_t seq)
{
  snprintf(out, kPathMax, "%s/%lu.bin", dir, static_cast<unsigned long>(seq));
}

} // namespace

BabyStore::BabyStore(KvStore &kv, BabyFs &fs, NowFn now) : kv_(kv), fs_(fs), now_(now)
{
  static_assert(sizeof(FileHeader) == 8, "the 8-byte header of the files is part of their format");
  memset(slots_, 0, sizeof(slots_));
  memset(&telemetryProfile_, 0, sizeof(telemetryProfile_));
  memset(archive_, 0, sizeof(archive_));
  memset(cloudQueue_, 0, sizeof(cloudQueue_));
  memset(wipeNames_, 0, sizeof(wipeNames_));
}

// ---------------- Cloud event queue ----------------
// Small ring: it only has to absorb a burst while offline. The oldest event
// is dropped if it ever fills: losing the oldest beats blocking the task.

void BabyStore::cloudPush(uint8_t type, const BabyProfile *p, uint16_t grams)
{
  const int tail = (cloudHead_ + cloudCount_) % kCloudQueueCap;
  if (cloudCount_ == kCloudQueueCap) {
    cloudHead_ = (cloudHead_ + 1) % kCloudQueueCap; // drop the oldest
    stats_.cloud_dropped++;
  } else {
    cloudCount_++;
  }
  BabyCloudEvent &e = cloudQueue_[tail];
  e.type            = type;
  e.ts              = now_();
  e.weightGrams     = grams;
  e.profile         = *p;
}

bool BabyStore::peekCloudEvent(BabyCloudEvent *out) const
{
  if (cloudCount_ == 0) {
    return false;
  }
  *out = cloudQueue_[cloudHead_];
  return true;
}

void BabyStore::popCloudEvent()
{
  if (cloudCount_ == 0) {
    return;
  }
  cloudHead_ = (cloudHead_ + 1) % kCloudQueueCap;
  cloudCount_--;
}

const BabyProfile *BabyStore::currentOccupant() const
{
  if (activeSeq_ != 0) {
    const int i = baby_find_slot_by_seq(slots_, activeSeq_);
    if (i >= 0) {
      return &slots_[i];
    }
  }
  const BabyProfile *newest = nullptr;
  for (int i = 0; i < BABY_ACTIVE_SLOTS; i++) {
    if (slots_[i].slotUsed && (newest == nullptr || slots_[i].seq > newest->seq)) {
      newest = &slots_[i];
    }
  }
  return newest;
}

const BabyProfile *BabyStore::telemetryProfile() const
{
  const BabyProfile *p = currentOccupant();
  if (p != nullptr) {
    return p;
  }
  return telemetryHasSnapshot_ ? &telemetryProfile_ : nullptr;
}

// ---------------- NVS ----------------

void BabyStore::kvCheck(KvStatus s)
{
  if (s != KvStatus::Ok) {
    stats_.kv_errors++;
  }
}

void BabyStore::persistSlot(int i)
{
  if (slots_[i].slotUsed) {
    kvCheck(kv_.setBlob(NS_BABY, SLOT_KEYS[i], &slots_[i], sizeof(BabyProfile)));
  } else {
    kvCheck(kv_.eraseKey(NS_BABY, SLOT_KEYS[i]));
  }
}

// ---------------- Files ----------------

bool BabyStore::readHeader(int f, FileHeader *h)
{
  return fs_.readAt(f, 0, h, sizeof(FileHeader));
}

void BabyStore::writeHeader(int f, const FileHeader &h)
{
  if (!fs_.writeAt(f, 0, &h, sizeof(FileHeader))) {
    stats_.fs_errors++;
  }
}

void BabyStore::closeFile(int f)
{
  if (!fs_.close(f)) {
    stats_.fs_errors++;
  }
}

// A header out of range (a damaged file) is not followed: with a count above
// the cap a reading loop would run for billions of turns, and a write index
// past the cap would grow the file without end.
bool BabyStore::headerValid(const FileHeader &h, uint32_t cap)
{
  return h.count <= cap && h.writeIndex < cap && (h.count == cap || h.writeIndex == h.count);
}

// ---------------- Index of the archived weight curves ----------------

bool BabyStore::archiveVisit(void *ctx, const char *name, uint32_t bytes)
{
  auto *self         = static_cast<BabyStore *>(ctx);
  const uint32_t seq = static_cast<uint32_t>(strtoul(name, nullptr, 10));
  if (seq == 0) {
    return true;
  }
  if (self->archiveCount_ < kArchiveMax) {
    self->archive_[self->archiveCount_].seq   = seq;
    self->archive_[self->archiveCount_].bytes = bytes;
    self->archiveCount_++;
    return true;
  }
  // More curves than the index holds (left by the current firmware, which has
  // the same index of 128 but an audit log of 1000): the index keeps the
  // newest, so that the budget always works on the curves archived last.
  const int oldest = baby_archive_pick_eviction(self->archive_, self->archiveCount_);
  if (oldest >= 0 && self->archive_[oldest].seq < seq) {
    self->archive_[oldest].seq   = seq;
    self->archive_[oldest].bytes = bytes;
  }
  return true;
}

void BabyStore::archiveIndexRebuild()
{
  archiveCount_ = 0;
  fs_.list(WEIGHT_ARCHIVE_DIR, archiveVisit, this);
}

void BabyStore::archiveIndexRemove(uint32_t seq)
{
  for (int i = 0; i < archiveCount_; i++) {
    if (archive_[i].seq == seq) {
      archive_[i] = archive_[archiveCount_ - 1];
      archiveCount_--;
      return;
    }
  }
}

// ---------------- Audit log ----------------

int BabyStore::historyOpen()
{
  if (fs_.exists(HISTORY_PATH)) {
    return fs_.open(HISTORY_PATH, BabyFs::Mode::Update);
  }
  const int f = fs_.open(HISTORY_PATH, BabyFs::Mode::Create);
  if (f < 0) {
    return -1;
  }
  const FileHeader h = {0, 0};
  writeHeader(f, h);
  return f;
}

void BabyStore::historyTombstone(uint32_t seq)
{
  const int f = historyOpen();
  if (f < 0) {
    stats_.fs_errors++;
    return;
  }
  FileHeader h;
  if (!readHeader(f, &h) || !headerValid(h, BABY_HISTORY_CAP)) {
    closeFile(f);
    return;
  }
  uint8_t rec[BABY_HISTORY_RECORD_SIZE];
  for (uint32_t i = 0; i < h.count; i++) {
    const uint32_t pos = sizeof(FileHeader) + i * BABY_HISTORY_RECORD_SIZE;
    if (!fs_.readAt(f, pos, rec, sizeof(rec))) {
      break;
    }
    BabyProfile p;
    if (baby_history_decode(rec, &p) && p.seq == seq) {
      rec[0] = 0; // valid = false
      if (!fs_.writeAt(f, pos, rec, sizeof(rec))) {
        stats_.fs_errors++;
      }
      break;
    }
  }
  closeFile(f);
}

// The oldest archived curve goes. For the budget of the archive its audit
// record is marked as not valid too (the budget came first); for the cap of
// the index of curves the record stays: the history keeps up to
// BABY_HISTORY_CAP babies, only the oldest of them without their curve.
void BabyStore::evictOldestArchived(bool keep_record)
{
  const int idx = baby_archive_pick_eviction(archive_, archiveCount_);
  if (idx < 0) {
    return;
  }
  const uint32_t seq = archive_[idx].seq;
  char path[kPathMax];
  weightPath(path, WEIGHT_ARCHIVE_DIR, seq);
  fs_.remove(path);
  archiveIndexRemove(seq);
  if (!keep_record) {
    historyTombstone(seq);
  }
  stats_.budget_evictions++;
}

// Appends the audit record. With the log full, the record it overwrites takes
// its archived weight curve with it (the cap of the audit log came first).
void BabyStore::historyAppend(const BabyProfile *p)
{
  const int f = historyOpen();
  if (f < 0) {
    stats_.fs_errors++;
    return;
  }
  FileHeader h;
  if (!readHeader(f, &h)) {
    h = {0, 0};
  }
  if (!headerValid(h, BABY_HISTORY_CAP)) {
    stats_.bad_headers++; // the next start-up drops this log (another layout)
    closeFile(f);
    return;
  }
  CircularCursor c = {h.writeIndex, h.count};
  if (c.count >= BABY_HISTORY_CAP) {
    const uint32_t oldestPos = circ_oldest(&c, BABY_HISTORY_CAP);
    uint8_t oldRec[BABY_HISTORY_RECORD_SIZE];
    if (fs_.readAt(f, sizeof(FileHeader) + oldestPos * BABY_HISTORY_RECORD_SIZE, oldRec,
                   sizeof(oldRec))) {
      BabyProfile old;
      if (baby_history_decode(oldRec, &old)) {
        char path[kPathMax];
        weightPath(path, WEIGHT_ARCHIVE_DIR, old.seq);
        fs_.remove(path);
        archiveIndexRemove(old.seq);
      }
    }
  }
  const uint32_t pos = circ_advance(&c, BABY_HISTORY_CAP);
  uint8_t rec[BABY_HISTORY_RECORD_SIZE];
  baby_history_encode(p, true, rec);
  if (!fs_.writeAt(f, sizeof(FileHeader) + pos * BABY_HISTORY_RECORD_SIZE, rec, sizeof(rec))) {
    stats_.fs_errors++;
  }
  h.writeIndex = c.writeIndex;
  h.count      = c.count;
  writeHeader(f, h);
  closeFile(f);
}

// The audit log has fixed-size records and no version field: a log written
// with another record size would be read at the wrong stride, and garbage
// would be shown as a clinical record. A log whose size does not match its
// own count is of another layout: it is dropped, with the archived weight
// curves that are only reachable through it.
void BabyStore::historyResetIfIncompatible()
{
  if (!fs_.exists(HISTORY_PATH)) {
    return;
  }
  const int f = fs_.open(HISTORY_PATH, BabyFs::Mode::Read);
  if (f < 0) {
    return;
  }
  const uint32_t actual = fs_.size(f);
  FileHeader h          = {0, 0}; // a header too short to read stays all-zero
  const bool headerOk   = readHeader(f, &h);
  closeFile(f);

  const uint32_t stored   = (h.count > BABY_HISTORY_CAP) ? BABY_HISTORY_CAP : h.count;
  const uint32_t expected = sizeof(FileHeader) + stored * BABY_HISTORY_RECORD_SIZE;
  // A header that the writes refuse (headerValid()) is dropped too: kept,
  // no record would ever be written again (review of PR #62).
  if (headerOk && h.count <= BABY_HISTORY_CAP && actual == expected &&
      headerValid(h, BABY_HISTORY_CAP)) {
    return;
  }
  fs_.remove(HISTORY_PATH);
  wipeDir(WEIGHT_ARCHIVE_DIR);
  stats_.history_resets++;
}

// ---------------- Weight curves ----------------

void BabyStore::weightAppend(uint32_t seq, uint32_t timestamp, uint16_t grams)
{
  char path[kPathMax];
  weightPath(path, WEIGHT_ACTIVE_DIR, seq);
  int f;
  if (fs_.exists(path)) {
    f = fs_.open(path, BabyFs::Mode::Update);
  } else {
    fs_.mkdir(WEIGHT_ACTIVE_DIR);
    f = fs_.open(path, BabyFs::Mode::Create);
    if (f >= 0) {
      const FileHeader h = {0, 0};
      writeHeader(f, h);
    }
  }
  if (f < 0) {
    stats_.fs_errors++;
    return;
  }
  FileHeader h;
  if (!readHeader(f, &h)) {
    h = {0, 0};
  }
  if (!headerValid(h, BABY_WEIGHT_POINT_CAP)) {
    // Damaged: the curve starts again rather than grow the file without end.
    stats_.bad_headers++;
    h = {0, 0};
  }

  // A weight equal to the last stored point is not stored again.
  if (h.count > 0) {
    const uint32_t lastPos = (h.writeIndex + BABY_WEIGHT_POINT_CAP - 1) % BABY_WEIGHT_POINT_CAP;
    uint8_t buf[BABY_WEIGHT_POINT_SIZE];
    if (fs_.readAt(f, sizeof(FileHeader) + lastPos * BABY_WEIGHT_POINT_SIZE, buf, sizeof(buf))) {
      uint32_t ts;
      uint16_t lastGrams;
      baby_weight_point_decode(buf, &ts, &lastGrams);
      if (!baby_weight_should_append(true, lastGrams, grams)) {
        closeFile(f);
        return;
      }
    }
  }

  CircularCursor c   = {h.writeIndex, h.count};
  const uint32_t pos = circ_advance(&c, BABY_WEIGHT_POINT_CAP);
  uint8_t buf[BABY_WEIGHT_POINT_SIZE];
  baby_weight_point_encode(timestamp, grams, buf);
  if (!fs_.writeAt(f, sizeof(FileHeader) + pos * BABY_WEIGHT_POINT_SIZE, buf, sizeof(buf))) {
    stats_.fs_errors++;
  }
  h.writeIndex = c.writeIndex;
  h.count      = c.count;
  writeHeader(f, h);
  closeFile(f);
}

// ---------------- To the history ----------------
// One routine, two ways in: a slot evicted to make room, and a discharge.

void BabyStore::archiveProfile(int slotIdx)
{
  BabyProfile *p     = &slots_[slotIdx];
  const uint32_t seq = p->seq;

  // Size of the weight curve about to enter the archive (0 if none).
  uint32_t incomingBytes = 0;
  char activePath[kPathMax];
  weightPath(activePath, WEIGHT_ACTIVE_DIR, seq);
  const bool hasWeightFile = fs_.exists(activePath);
  if (hasWeightFile) {
    const int f = fs_.open(activePath, BabyFs::Mode::Read);
    if (f >= 0) {
      incomingBytes = fs_.size(f);
      closeFile(f);
    }
  }

  // Room first (the budget of the archive); the cap of the audit log is
  // handled where the record is appended.
  while (baby_unified_eviction_check(0, BABY_HISTORY_CAP,
                                     baby_archive_total_bytes(archive_, archiveCount_),
                                     incomingBytes,
                                     BABY_WEIGHT_ARCHIVE_BUDGET_BYTES) == BABY_EVICT_WEIGHT_BUDGET) {
    const int before = archiveCount_;
    evictOldestArchived(false);
    if (archiveCount_ == before) {
      break; // nothing left to free
    }
  }
  // The index of curves is full: the oldest curve goes, its record stays.
  // Without this the new curve would be on disk but out of the index, and
  // the budget would never count it nor free it.
  while (hasWeightFile && archiveCount_ >= kArchiveMax) {
    const int before = archiveCount_;
    evictOldestArchived(true);
    if (archiveCount_ == before) {
      break;
    }
  }

  // The order below (record, curve, slot) is not atomic: a reset in between
  // leaves the profile in its slot and also in the history, or its curve in
  // the archive. The next start-up puts it back (repairInterruptedArchive()).
  historyAppend(p);

  if (hasWeightFile) {
    fs_.mkdir(WEIGHT_ARCHIVE_DIR);
    char archPath[kPathMax];
    weightPath(archPath, WEIGHT_ARCHIVE_DIR, seq);
    fs_.remove(archPath); // a leftover of an unclean shutdown
    if (!fs_.rename(activePath, archPath)) {
      stats_.fs_errors++;
    } else if (archiveCount_ < kArchiveMax) {
      archive_[archiveCount_].seq   = seq;
      archive_[archiveCount_].bytes = incomingBytes;
      archiveCount_++;
    }
  }

  p->slotUsed = false;
  persistSlot(slotIdx);
  if (activeSeq_ == seq) {
    setActiveSeq(0);
  }
  stats_.archived++;
}

// The seq of the newest record of the audit log (valid or not), 0 if none;
// *valid says whether it is valid. One record is read: the newest is the
// last one appended.
uint32_t BabyStore::newestHistorySeq(bool *valid)
{
  if (valid != nullptr) {
    *valid = false;
  }
  if (!fs_.exists(HISTORY_PATH)) {
    return 0;
  }
  const int f = fs_.open(HISTORY_PATH, BabyFs::Mode::Read);
  if (f < 0) {
    return 0;
  }
  uint32_t seq = 0;
  FileHeader h;
  if (readHeader(f, &h) && headerValid(h, BABY_HISTORY_CAP) && h.count > 0) {
    const uint32_t pos = (h.writeIndex + BABY_HISTORY_CAP - 1) % BABY_HISTORY_CAP;
    uint8_t rec[BABY_HISTORY_RECORD_SIZE];
    if (fs_.readAt(f, sizeof(FileHeader) + pos * BABY_HISTORY_RECORD_SIZE, rec, sizeof(rec))) {
      // decode fills the profile whether the record is valid or not.
      BabyProfile p;
      const bool ok = baby_history_decode(rec, &p);
      seq           = p.seq;
      if (valid != nullptr) {
        *valid = ok;
      }
    }
  }
  closeFile(f);
  return seq;
}

// A reset in the middle of archiveProfile() leaves the profile in its slot
// and also as the newest record of the history, and maybe its curve in the
// archive. The slot is what counts (the stay goes on): the record is marked as
// not valid and the curve goes back to the active ones. Only the newest
// record and the curves of the three slots are looked at.
void BabyStore::repairInterruptedArchive()
{
  bool newestValid      = false;
  const uint32_t newest = newestHistorySeq(&newestValid);
  for (int i = 0; i < BABY_ACTIVE_SLOTS; i++) {
    if (!slots_[i].slotUsed) {
      continue;
    }
    const uint32_t seq = slots_[i].seq;
    bool repaired      = false;
    if (newestValid && newest == seq) {
      historyTombstone(seq);
      repaired = true;
    }
    char archPath[kPathMax];
    weightPath(archPath, WEIGHT_ARCHIVE_DIR, seq);
    if (fs_.exists(archPath)) {
      char activePath[kPathMax];
      weightPath(activePath, WEIGHT_ACTIVE_DIR, seq);
      if (!fs_.exists(activePath)) {
        fs_.mkdir(WEIGHT_ACTIVE_DIR);
        if (fs_.rename(archPath, activePath)) {
          archiveIndexRemove(seq);
          repaired = true;
        } else {
          stats_.fs_errors++;
        }
      }
    }
    if (repaired) {
      stats_.repaired++;
    }
  }
}

// ---------------- Public ----------------

void BabyStore::init()
{
  memset(slots_, 0, sizeof(slots_));
  nextSeq_   = 1;
  activeSeq_ = 0;
  uint32_t v = 0;
  if (kv_.getU32(NS_BABY, KEY_NEXT_SEQ, &v) == KvStatus::Ok) {
    nextSeq_ = v;
  }
  if (kv_.getU32(NS_BABY, KEY_ACTIVE_SEQ, &v) == KvStatus::Ok) {
    activeSeq_ = v;
  }
  for (int i = 0; i < BABY_ACTIVE_SLOTS; i++) {
    // The slots are the structure as it is in memory: a firmware with another
    // layout finds another size here and starts the slot empty instead of
    // reading the old bytes as something else. Counted: losing an active
    // profile is seen by the ward and must not pass for a glitch.
    BabyProfile loaded;
    size_t len        = sizeof(loaded);
    const KvStatus st = kv_.getBlob(NS_BABY, SLOT_KEYS[i], &loaded, &len);
    if (st == KvStatus::Ok && len == sizeof(BabyProfile)) {
      slots_[i] = loaded;
    } else if (st != KvStatus::Missing) {
      stats_.slots_reset++;
    }
  }
  historyResetIfIncompatible();
  archiveIndexRebuild();
  repairInterruptedArchive();
  // createProfile() goes on when the write of nextSeq fails: if the slot was
  // stored, the nextSeq read back here is that of before, and the next new
  // baby would get the seq of one that is kept (its slot, its weight curve).
  // Never below the seq of a profile in a slot, of an archived curve or of
  // the newest record of the history: a profile archived after such a lost
  // write would otherwise share its seq with the next new baby (its curve
  // overwritten at that baby's discharge, two records with one seq).
  for (int i = 0; i < BABY_ACTIVE_SLOTS; i++) {
    if (slots_[i].slotUsed && slots_[i].seq >= nextSeq_) {
      nextSeq_ = slots_[i].seq + 1;
    }
  }
  // A seq of 0xFFFFFFFF (a name strtoul saturated, a damaged record) would
  // wrap nextSeq_ to 0, which means "no profile": it is not taken.
  for (int i = 0; i < archiveCount_; i++) {
    if (archive_[i].seq != UINT32_MAX && archive_[i].seq >= nextSeq_) {
      nextSeq_ = archive_[i].seq + 1;
    }
  }
  const uint32_t newest = newestHistorySeq();
  if (newest != UINT32_MAX && newest >= nextSeq_) {
    nextSeq_ = newest + 1;
  }
}

void BabyStore::getSlots(BabyProfile out[BABY_ACTIVE_SLOTS]) const
{
  memcpy(out, slots_, sizeof(slots_));
}

const BabyProfile *BabyStore::findBySeq(uint32_t seq) const
{
  const int i = baby_find_slot_by_seq(slots_, seq);
  return (i >= 0) ? &slots_[i] : nullptr;
}

uint32_t BabyStore::createProfile(const char *name, uint8_t gestWeeks)
{
  int slot = baby_find_free_slot(slots_);
  if (slot < 0) {
    slot = baby_pick_eviction_slot(slots_, activeSeq_);
    if (slot < 0) {
      return 0; // no slot may be evicted
    }
    archiveProfile(slot);
  }

  BabyProfile *p = &slots_[slot];
  memset(p, 0, sizeof(BabyProfile));
  // nextSeq is stored BEFORE the slot is marked used: a reset in between loses
  // only the creation in progress, and never hands out again the seq of a
  // profile already committed.
  const uint32_t seq = nextSeq_++;
  kvCheck(kv_.setU32(NS_BABY, KEY_NEXT_SEQ, nextSeq_));

  p->seq   = seq;
  size_t j = 0;
  for (size_t i = 0; name != nullptr && name[i] != '\0' && j < BABY_NAME_LEN - 1; i++) {
    if (name[i] == ',') {
      continue; // the protocol separates its fields with commas
    }
    p->name[j++] = name[i];
  }
  p->name[j]        = '\0';
  p->gestWeeks      = gestWeeks;
  p->weightGrams    = 0;
  p->admissionEpoch = now_();
  p->dischargeEpoch = 0;
  p->outcome        = BABY_OUTCOME_UNKNOWN;
  p->slotUsed       = true;
  persistSlot(slot);
  attributesDirty_ = true;
  telemetryDirty_  = true;
  return seq;
}

bool BabyStore::recordWeight(uint32_t seq, uint16_t grams)
{
  const int i = baby_find_slot_by_seq(slots_, seq);
  if (i < 0) {
    return false;
  }
  if (grams == 0) {
    return true; // SKIP: nothing stored
  }
  slots_[i].weightGrams = grams;
  persistSlot(i);
  weightAppend(seq, now_(), grams);
  cloudPush(BABY_EVT_WEIGHT, &slots_[i], grams);
  attributesDirty_ = true;
  telemetryDirty_  = true;
  return true;
}

bool BabyStore::recordKangaroo(uint32_t seq)
{
  const int i = baby_find_slot_by_seq(slots_, seq);
  if (i < 0) {
    return false;
  }
  if (slots_[i].kangarooCount < 0xFFFFu) {
    slots_[i].kangarooCount++;
  }
  // 0 while the clock is not set: the count still goes up, so the event is
  // not lost just because there is no date for it.
  slots_[i].lastKangarooEpoch = now_();
  persistSlot(i);
  telemetryDirty_ = true;
  cloudPush(BABY_EVT_KANGAROO, &slots_[i], 0);
  attributesDirty_ = true;
  return true;
}

bool BabyStore::setSex(uint32_t seq, uint8_t sex)
{
  const int i = baby_find_slot_by_seq(slots_, seq);
  if (i < 0) {
    return false;
  }
  sex = baby_sex_sanitize(sex);
  if (slots_[i].sex == sex) {
    return true; // a repeat: no write
  }
  slots_[i].sex = sex;
  persistSlot(i);
  attributesDirty_ = true;
  telemetryDirty_  = true;
  return true;
}

// The three counters of therapy: a sum that saturates, so none wraps to zero
// after a very long stay.
bool BabyStore::addTherapyMinutes(uint32_t seq, uint32_t minutes, uint32_t BabyProfile::*field)
{
  if (minutes == 0) {
    return true;
  }
  const int i = baby_find_slot_by_seq(slots_, seq);
  if (i < 0) {
    return false;
  }
  const uint32_t cur = slots_[i].*field;
  uint32_t total     = cur + minutes;
  if (total < cur) {
    total = 0xFFFFFFFFu;
  }
  slots_[i].*field = total;
  persistSlot(i);
  attributesDirty_ = true;
  telemetryDirty_  = true;
  return true;
}

bool BabyStore::addPhototherapyMinutes(uint32_t seq, uint32_t minutes)
{
  return addTherapyMinutes(seq, minutes, &BabyProfile::phototherapyMinutes);
}

bool BabyStore::addThermoMinutes(uint32_t seq, uint32_t minutes)
{
  return addTherapyMinutes(seq, minutes, &BabyProfile::thermoMinutes);
}

bool BabyStore::addHumidityMinutes(uint32_t seq, uint32_t minutes)
{
  return addTherapyMinutes(seq, minutes, &BabyProfile::humidityMinutes);
}

bool BabyStore::discharge(uint32_t seq, uint8_t outcome, uint8_t cause)
{
  const int i = baby_find_slot_by_seq(slots_, seq);
  if (i < 0) {
    return false;
  }
  slots_[i].dischargeEpoch = now_();
  slots_[i].outcome        = outcome;
  slots_[i].cause          = cause;
  // Kept for telemetry, and queued for the cloud, before the slot is freed:
  // this one event is the row of the baby in the table of stays.
  telemetryProfile_     = slots_[i];
  telemetryHasSnapshot_ = true;
  cloudPush(BABY_EVT_DISCHARGE, &slots_[i], slots_[i].weightGrams);
  archiveProfile(i);
  attributesDirty_ = true;
  telemetryDirty_  = true;
  return true;
}

bool BabyStore::wipeVisit(void *ctx, const char *name, uint32_t)
{
  auto *self = static_cast<BabyStore *>(ctx);
  if (self->wipeNameCount_ >= kWipeBatch) {
    return false;
  }
  snprintf(self->wipeNames_[self->wipeNameCount_], kWipeNameLen, "%s", name);
  self->wipeNameCount_++;
  return true;
}

// Removes every regular file of dir; the directory itself stays. By batches:
// the names are collected first and the files deleted after, never while the
// directory is being walked.
int BabyStore::wipeDir(const char *dir)
{
  int removed = 0;
  for (;;) {
    wipeNameCount_ = 0;
    if (fs_.list(dir, wipeVisit, this) < 0 || wipeNameCount_ == 0) {
      break;
    }
    int removedNow = 0;
    for (int i = 0; i < wipeNameCount_; i++) {
      char path[kPathMax + kWipeNameLen];
      snprintf(path, sizeof(path), "%s/%s", dir, wipeNames_[i]);
      if (fs_.remove(path)) {
        removedNow++;
      }
    }
    removed += removedNow;
    if (removedNow == 0) {
      stats_.fs_errors++; // files that cannot be removed: do not loop for ever
      break;
    }
  }
  return removed;
}

int BabyStore::wipeAll()
{
  int removed = 0;
  if (fs_.remove(HISTORY_PATH)) {
    removed++;
  }
  removed += wipeDir(WEIGHT_ACTIVE_DIR);
  removed += wipeDir(WEIGHT_ARCHIVE_DIR);

  kvCheck(kv_.eraseNamespace(NS_BABY));

  memset(slots_, 0, sizeof(slots_));
  nextSeq_              = 1;
  activeSeq_            = 0;
  archiveCount_         = 0;
  telemetryHasSnapshot_ = false;
  telemetryDirty_       = false;
  cloudHead_            = 0;
  cloudCount_           = 0;
  attributesDirty_      = true;
  return removed;
}

void BabyStore::setActiveSeq(uint32_t seq)
{
  if (activeSeq_ != seq) {
    attributesDirty_ = true;
  }
  activeSeq_ = seq;
  kvCheck(kv_.setU32(NS_BABY, KEY_ACTIVE_SEQ, seq));
}

bool BabyStore::deriveAgeDays(uint32_t seq, uint16_t *ageDays) const
{
  const BabyProfile *p = findBySeq(seq);
  if (p == nullptr) {
    return false;
  }
  const uint32_t now = now_();
  return baby_derive_age_days(p->admissionEpoch, now, now != 0, ageDays);
}

uint32_t BabyStore::readHistoryPage(uint32_t page, uint32_t pageSize, BabyProfile *out,
                                    uint32_t *totalCount)
{
  *totalCount = 0;
  if (!fs_.exists(HISTORY_PATH)) {
    return 0;
  }
  const int f = fs_.open(HISTORY_PATH, BabyFs::Mode::Read);
  if (f < 0) {
    stats_.fs_errors++;
    return 0;
  }
  FileHeader h;
  if (!readHeader(f, &h) || !headerValid(h, BABY_HISTORY_CAP)) {
    closeFile(f);
    return 0;
  }
  // A page beyond any record (the page number comes from the display): none,
  // instead of a product that wraps round to an early page.
  if (pageSize == 0 || page > BABY_HISTORY_CAP / pageSize) {
    closeFile(f);
    return 0;
  }

  // From the newest to the oldest, skipping the records marked as not valid.
  // Two passes: count, then take the page.
  uint8_t rec[BABY_HISTORY_RECORD_SIZE];

  uint32_t valid = 0;
  for (uint32_t k = 0; k < h.count; k++) {
    const uint32_t pos = (h.writeIndex + BABY_HISTORY_CAP - 1 - k) % BABY_HISTORY_CAP;
    if (h.count < BABY_HISTORY_CAP && pos >= h.count) {
      continue;
    }
    if (!fs_.readAt(f, sizeof(FileHeader) + pos * BABY_HISTORY_RECORD_SIZE, rec, sizeof(rec))) {
      continue;
    }
    if (rec[0] != 0) {
      valid++;
    }
  }
  *totalCount = valid;

  uint32_t written         = 0;
  uint32_t validSeen       = 0;
  const uint32_t startRank = page * pageSize;
  for (uint32_t k = 0; k < h.count && written < pageSize; k++) {
    const uint32_t pos = (h.writeIndex + BABY_HISTORY_CAP - 1 - k) % BABY_HISTORY_CAP;
    if (h.count < BABY_HISTORY_CAP && pos >= h.count) {
      continue;
    }
    if (!fs_.readAt(f, sizeof(FileHeader) + pos * BABY_HISTORY_RECORD_SIZE, rec, sizeof(rec))) {
      continue;
    }
    BabyProfile p;
    if (!baby_history_decode(rec, &p)) {
      continue;
    }
    if (validSeen++ < startRank) {
      continue;
    }
    out[written++] = p;
  }
  closeFile(f);
  return written;
}

uint32_t BabyStore::readWeightHistory(uint32_t seq, BabyWeightPoint *out, uint32_t maxOut)
{
  char path[kPathMax];
  weightPath(path, WEIGHT_ACTIVE_DIR, seq);
  if (!fs_.exists(path)) {
    weightPath(path, WEIGHT_ARCHIVE_DIR, seq);
    if (!fs_.exists(path)) {
      return 0;
    }
  }
  const int f = fs_.open(path, BabyFs::Mode::Read);
  if (f < 0) {
    stats_.fs_errors++;
    return 0;
  }
  FileHeader h;
  if (!readHeader(f, &h) || h.count == 0) {
    closeFile(f);
    return 0;
  }
  if (!headerValid(h, BABY_WEIGHT_POINT_CAP)) {
    stats_.bad_headers++;
    closeFile(f);
    return 0;
  }

  uint32_t indices[BABY_WEIGHT_HISTORY_MAX_OUT];
  if (maxOut > BABY_WEIGHT_HISTORY_MAX_OUT) {
    maxOut = BABY_WEIGHT_HISTORY_MAX_OUT;
  }
  const uint32_t n = baby_downsample_indices(h.count, maxOut, indices);

  // Days count from the admission when it is known; if not, from the first
  // point that has a time.
  uint32_t baseEpoch        = 0;
  const BabyProfile *active = findBySeq(seq);
  if (active != nullptr && active->admissionEpoch != 0) {
    baseEpoch = active->admissionEpoch;
  }

  const CircularCursor cur = {h.writeIndex, h.count};
  const uint32_t oldest    = circ_oldest(&cur, BABY_WEIGHT_POINT_CAP);

  uint32_t written = 0;
  for (uint32_t i = 0; i < n; i++) {
    // indices are ranks from the oldest; rank -> place in the file.
    const uint32_t pos = (oldest + indices[i]) % BABY_WEIGHT_POINT_CAP;
    uint8_t buf[BABY_WEIGHT_POINT_SIZE];
    if (!fs_.readAt(f, sizeof(FileHeader) + pos * BABY_WEIGHT_POINT_SIZE, buf, sizeof(buf))) {
      continue;
    }
    uint32_t ts;
    uint16_t grams;
    baby_weight_point_decode(buf, &ts, &grams);
    // The first point WITH a time sets the base, not the first one: a point
    // taken without a clock has ts = 0, and as a base it would turn every
    // later point into an offset of some 20 000 days.
    if (baseEpoch == 0 && ts != 0) {
      baseEpoch = ts;
    }
    // No base, or no time in the point: day 0, "unknown" for the display.
    uint32_t dayOff = (baseEpoch != 0 && ts >= baseEpoch) ? (ts - baseEpoch) / 86400u : 0;
    if (dayOff > 0xFFFFu) {
      dayOff = 0xFFFFu;
    }
    out[written].dayOffset   = static_cast<uint16_t>(dayOff);
    out[written].weightGrams = grams;
    written++;
  }
  closeFile(f);
  return written;
}
