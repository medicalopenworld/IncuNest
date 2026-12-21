#include "system/trend_persist.h"

#include <atomic>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include "disp_trend_file.h"
#include "disp_trend_journal.h"
#include "disp_trend_policy.h"
#include "system/disp_fs.h"

// State machine. ALL the work is spread over bounded passes (one call to
// TrendPersist_Service does ONE slice) and nothing starts or goes on while an
// alarm is present or the link with the board is down (io_allowed):
//
//   restore:  Idle -> RestoreRead (open + reserve) -> RestoreRead* (4 kB per
//             pass) -> [JnlRead* (4 kB per pass) -> Merge* (snapshot + journal
//             in a temporary ring and back to a file image, in slices)] ->
//             RestoreRun* (CRC and writing in slices)
//   append:   Idle -> Idle (one single write of < 8 kB to /trend.jnl)
//   dump:     Idle -> DumpSerialize* (series and CRC in slices) ->
//             DumpWrite* (4 kB per pass, >= 50 ms apart) -> Idle
//
// Every 30 min the new slots are APPENDED to the journal if what is on disk
// is still in step with the model; the full snapshot (13 blocks: ~1 s of
// panel tremor on the current display, see disp_trend_journal.h) is only
// rewritten on compaction or when it is not in step.
//
// With io_allowed = false: a restore PAUSES where it is; a dump is ABORTED
// cleanly (the .tmp is discarded) and retried when due.
//
// DC only (DIF-145): a change of baby abandons whatever is in progress and
// removes the files; /trend.who ties the files to the baby they belong to.
namespace {

const char *TAG = "TrendPersist";
const char *kPath    = "/trend.bin";
const char *kTmpPath = "/trend.bin.tmp"; // DispFsAtomicWriter's temporary file
const char *kJnlPath = "/trend.jnl";
const char *kWhoPath = "/trend.who";
// A journal larger than this was not written by this firmware: it is ignored
// and the first dump replaces it.
constexpr size_t kJnlMaxBytes =
    static_cast<size_t>(TREND_JNL_MAX_RECORDS + TREND_JNL_APPEND_MAX_RECORDS) * TREND_JNL_REC_BYTES;
constexpr int kJnlApplyPerStep = 512;
constexpr int kMaxSerRestarts  = 5;

// /trend.who, 12 B, explicit little-endian:
//   0  4  magic "ITWH"
//   4  4  u32 activeSeq of the baby the trend belongs to (0: nobody)
//   8  4  CRC-32/IEEE of bytes 0..7
constexpr size_t kWhoBytes = 12;
constexpr uint8_t kWhoMagic[4] = {'I', 'T', 'W', 'H'};

enum class Phase : uint8_t {
  Idle,
  RestoreRead,
  JnlRead,
  Merge,
  RestoreRun,
  DumpSerialize,
  DumpWrite,
};
Phase s_phase = Phase::Idle;

const char *phaseName(Phase p)
{
  switch (p) {
  case Phase::Idle: return "idle";
  case Phase::RestoreRead: return "restore_read";
  case Phase::JnlRead: return "jnl_read";
  case Phase::Merge: return "merge";
  case Phase::RestoreRun: return "restore_run";
  case Phase::DumpSerialize: return "dump_serialize";
  case Phase::DumpWrite: return "dump_write";
  }
  return "?";
}

// --- restore ---
bool s_restoreDone = false;
DispFsReader s_reader;
uint8_t *s_rbuf = nullptr;
size_t s_rlen   = 0;
size_t s_roff   = 0;
TrendRestoreJob s_rjob;
uint32_t s_restoreStartMs = 0;
int s_restoreSteps        = 0;
// A file rejected as FUTURE or STALE may come from a clock that was wrong
// (A3): it is retried ONCE when the clock is corrected, and until then (or
// until the grace passes) the dump does not overwrite it.
bool s_rejected            = false;
bool s_retried             = false;
uint32_t s_rejectedAtMs    = 0;
uint32_t s_shiftsAtReject  = 0;

// --- dump ---
TrendDumpState s_dump;
bool s_dumpInit = false;
std::atomic<bool> s_lockRequest{false};
// The staging buffer is a SNAPSHOT rebuilt in slices; it lives in PSRAM
// (~104 kB) only while the dump lasts: nothing in internal SRAM.
uint8_t *s_stage      = nullptr;
size_t s_stageCap     = 0;
size_t s_stageLen     = 0;
size_t s_stageOff     = 0;
int64_t s_stageNewest = 0;
uint32_t s_lastChunkMs = 0;
uint32_t s_startMs     = 0;
int s_serSteps         = 0;
int s_serRestarts      = 0;
TrendSerializer s_ser;
DispFsAtomicWriter s_writer;
uint32_t s_stageShifts = 0;

// --- journal ---
// true if what is on disk (snapshot + journal) is the model up to
// s_dump.lastDumpedSlot WITH THE SAME slot labels: only then can the journal
// be appended to. A relabelling by the time (clockShifts), a broken journal or
// no snapshot force a full snapshot.
bool s_diskInSync      = false;
uint32_t s_shiftsAtSync = 0;
int s_jnlRecords       = 0; // records in the journal: at the cap it is compacted
// restore: reading of the journal and merge with the snapshot
uint8_t *s_jbuf  = nullptr;
size_t s_jlen    = 0;
size_t s_joff    = 0;
bool s_jnlBroken = false;
int s_mergeStage = 0;
int16_t *s_mblock     = nullptr;
TrendEvents *s_mevents = nullptr;
TrendStore s_mstore;
TrendRestoreJob s_mjob;
TrendJnlApply s_mapply;
TrendSerializer s_mser;
uint8_t *s_mimg = nullptr;

// --- owner of the files (DC) ---
std::atomic<bool> s_babyChange{false};
bool s_purgePending  = false;
bool s_purgeForBaby  = false; // the pending removal comes from a change of baby
bool s_whoValid      = false; // s_whoOnDisk is what /trend.who holds
uint32_t s_whoOnDisk = 0;

// --- bench ---
std::atomic<int> s_benchForce{0}; // 0 none, 1 normal dump, 2 full snapshot
bool s_fsInfoDirty = true;
bool s_wasMounted  = false;
portMUX_TYPE s_statusMux = portMUX_INITIALIZER_UNLOCKED;
TrendPersistStatus s_status = {}; // phase == nullptr until the first pass
// Written only by the UI task; copied into s_status at the end of each pass.
TrendPersistStatus s_work = {};

void freeStage()
{
  if (s_stage != nullptr) {
    heap_caps_free(s_stage);
  }
  s_stage    = nullptr;
  s_stageLen = 0;
  s_stageOff = 0;
}

void freeMerge()
{
  if (s_jbuf != nullptr) heap_caps_free(s_jbuf);
  if (s_mblock != nullptr) heap_caps_free(s_mblock);
  if (s_mevents != nullptr) heap_caps_free(s_mevents);
  if (s_mimg != nullptr) heap_caps_free(s_mimg);
  s_jbuf    = nullptr;
  s_mblock  = nullptr;
  s_mevents = nullptr;
  s_mimg    = nullptr;
  s_jlen    = 0;
  s_joff    = 0;
}

void freeRestore()
{
  s_reader.close();
  if (s_rbuf != nullptr) {
    heap_caps_free(s_rbuf);
  }
  s_rbuf = nullptr;
  s_rlen = 0;
  s_roff = 0;
  freeMerge();
}

void failDump(uint32_t nowMs, const char *why)
{
  s_writer.abort();
  freeStage();
  s_phase = Phase::Idle;
  trend_dump_failed(&s_dump, nowMs);
  s_work.failures++;
  s_work.last    = TrendPersistLast::Failed;
  s_fsInfoDirty  = true;
  ESP_LOGE(TAG, "dump failed (%s); retry in %u s", why,
           static_cast<unsigned>(TREND_DUMP_PERIOD_MS / 1000));
}

// ------------------------------------------------------------ owner file (DC)

void putU32(uint8_t *p, uint32_t v)
{
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t getU32(const uint8_t *p)
{
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// false if it is missing, has another size, another magic or a bad CRC.
bool readWho(uint32_t *seq)
{
  uint8_t b[kWhoBytes + 1];
  size_t got = 0;
  if (!dispFsReadAll(kWhoPath, b, sizeof(b), &got) || got != kWhoBytes) {
    return false;
  }
  for (size_t i = 0; i < 4; i++) {
    if (b[i] != kWhoMagic[i]) {
      return false;
    }
  }
  if (trend_crc32(b, 8) != getU32(b + 8)) {
    return false;
  }
  *seq = getU32(b + 4);
  return true;
}

// Written AFTER the data it vouches for: a cut in between leaves data with no
// (or the old) owner, which the next start removes instead of restoring.
void writeWho(uint32_t seq)
{
  uint8_t b[kWhoBytes];
  for (size_t i = 0; i < 4; i++) {
    b[i] = kWhoMagic[i];
  }
  putU32(b + 4, seq);
  putU32(b + 8, trend_crc32(b, 8));
  if (dispFsWriteAtomic(kWhoPath, b, sizeof(b))) {
    s_whoValid  = true;
    s_whoOnDisk = seq;
  } else {
    // The data on disk now have no valid owner: a restart removes them. The
    // next dump tries again.
    s_whoValid = false;
    ESP_LOGW(TAG, "%s not written", kWhoPath);
  }
}

bool removeIfPresent(const char *path)
{
  return dispFsFileSize(path) < 0 || dispFsRemove(path);
}

// The owner file first: without it whatever is left behind is never
// restored. true if nothing of the trend remains on disk.
bool purgeFiles()
{
  bool ok = removeIfPresent(kWhoPath);
  ok      = removeIfPresent(kPath) && ok;
  ok      = removeIfPresent(kJnlPath) && ok;
  ok      = removeIfPresent(kTmpPath) && ok;
  s_whoValid    = false;
  s_fsInfoDirty = true;
  return ok;
}

// Forgets everything that tied the model to the files: whatever comes next
// starts from an empty disk.
void forgetDisk()
{
  s_diskInSync = false;
  s_jnlRecords = 0;
  s_rejected   = false;
  s_retried    = true; // nothing left to retry
}

// A change of baby: whatever is in progress is abandoned (no slice of the
// previous baby is written or read any more) and the files are removed when
// the I/O is allowed.
void abandonForBabyChange()
{
  if (s_phase == Phase::DumpSerialize || s_phase == Phase::DumpWrite) {
    s_writer.abort(); // discards the .tmp
    freeStage();
    s_work.aborts++;
    s_work.last = TrendPersistLast::Abandoned;
    ESP_LOGI(TAG, "dump abandoned: another baby took charge");
  } else if (s_phase != Phase::Idle) {
    freeRestore();
    ESP_LOGI(TAG, "restore abandoned: another baby took charge");
  }
  s_phase       = Phase::Idle;
  s_restoreDone = true; // what is on disk is not theirs: never restored
  s_work.restore_done = true;
  forgetDisk();
  s_purgePending = true;
  s_purgeForBaby = true;
}

// -------------------------------------------------------------------- restore

void finishRestoreEmpty()
{
  s_restoreDone       = true;
  s_work.restore_done = true;
}

// One pass to decide whether there is something to restore; the next ones
// read.
void startRestore(const TrendPersistInput &in)
{
  if (!dispFsBegin()) {
    // Without a valid image (deferred format pending or failed) there is no
    // file to restore: taken as done and, when the filesystem exists, the
    // first dump creates it.
    finishRestoreEmpty();
    return;
  }
  const int32_t binSize = dispFsFileSize(kPath);
  const int32_t jnlSize = dispFsFileSize(kJnlPath);
  if (binSize < 0 && jnlSize < 0) {
    ESP_LOGI(TAG, "no previous trend file");
    finishRestoreEmpty();
    return;
  }
  // DC: the files must belong to the baby in charge now (DIF-145).
  uint32_t who   = 0;
  const bool own = readWho(&who);
  if (!own || who != in.first_seq) {
    if (own) {
      ESP_LOGW(TAG, "trend files of another baby in charge: removed, the trend starts empty");
    } else {
      ESP_LOGW(TAG, "trend files without a valid %s: removed, the trend starts empty",
               kWhoPath);
    }
    if (!purgeFiles()) {
      ESP_LOGW(TAG, "some trend file not removed: again on the next pass");
      s_purgePending = true;
      s_purgeForBaby = false; // already counted as an owner purge
    }
    s_work.owner_purges++;
    forgetDisk();
    finishRestoreEmpty();
    return;
  }
  s_whoValid  = true;
  s_whoOnDisk = who;
  if (binSize <= 0) {
    ESP_LOGI(TAG, "no previous trend snapshot");
    finishRestoreEmpty();
    return;
  }
  const int32_t sz = s_reader.open(kPath);
  if (sz <= 0) {
    s_reader.close();
    finishRestoreEmpty();
    return;
  }
  s_rlen  = static_cast<size_t>(sz);
  s_roff  = 0;
  s_phase = Phase::RestoreRead;
}

void restoreFinished(TrendModel *m, uint32_t nowMs, bool *changed)
{
  const TrendRestoreResult r      = s_rjob.result;
  static const char *const kNames[] = {"OK", "INVALID", "FROM THE FUTURE", "STALE"};
  const char *name = kNames[static_cast<int>(r) < 4 ? static_cast<int>(r) : 1];
  if (r == TREND_RESTORE_OK) {
    ESP_LOGI(TAG, "restore %s: %d slots, %d events (file %u B, %d passes, %u ms)", name,
             s_rjob.restored, m->events.count, static_cast<unsigned>(s_rlen), s_restoreSteps,
             static_cast<unsigned>(nowMs - s_restoreStartMs));
  } else {
    ESP_LOGW(TAG, "restore %s (file %u B, %d passes)", name, static_cast<unsigned>(s_rlen),
             s_restoreSteps);
  }
  // What was restored IS what is on disk: the journal goes on from its last
  // slot (the gap up to the live samples goes in as "no data"). With the
  // journal broken, the first dump is a snapshot that replaces it.
  s_diskInSync = (r == TREND_RESTORE_OK) && !s_jnlBroken;
  if (s_diskInSync) {
    trend_dump_done(&s_dump, nowMs, s_rjob.info.lastSlot);
    s_shiftsAtSync = m->clockShifts;
    s_jnlRecords   = static_cast<int>(s_jlen / TREND_JNL_REC_BYTES);
  }
  freeRestore();
  s_phase = Phase::Idle;
  finishRestoreEmpty();
  *changed = (r == TREND_RESTORE_OK);
  if (r == TREND_RESTORE_OK) {
    s_work.restored        = true;
    s_work.restored_slots  = s_rjob.restored;
    s_work.restored_events = m->events.count;
  }
  if ((r == TREND_RESTORE_FUTURE || r == TREND_RESTORE_STALE) && !s_retried) {
    s_rejected       = true;
    s_rejectedAtMs   = nowMs;
    s_shiftsAtReject = m->clockShifts;
  } else {
    s_rejected = false;
  }
}

// Restore into the live model of the image in s_rbuf (the snapshot as it is,
// or the merge with the journal).
void beginLiveRestore(TrendModel *m, int64_t monoMs)
{
  trend_restore_begin(&s_rjob, s_rbuf, s_rlen, trend_clock_slot(&m->clock, monoMs), &m->store,
                      &m->events);
  s_phase = Phase::RestoreRun;
}

// With no usable journal the snapshot alone is restored.
void dropJournal(TrendModel *m, int64_t monoMs, const char *why)
{
  ESP_LOGW(TAG, "journal dropped (%s): the snapshot alone is restored", why);
  s_jnlBroken = true;
  freeMerge();
  beginLiveRestore(m, monoMs);
}

void startJnlRead(TrendModel *m, int64_t monoMs)
{
  s_jnlBroken      = false;
  const int32_t sz = dispFsFileSize(kJnlPath);
  if (sz <= 0) {
    beginLiveRestore(m, monoMs);
    return;
  }
  if (static_cast<size_t>(sz) > kJnlMaxBytes) {
    dropJournal(m, monoMs, "too large");
    return;
  }
  if (s_reader.open(kJnlPath) != sz) {
    s_reader.close();
    dropJournal(m, monoMs, "not opened");
    return;
  }
  s_jlen  = static_cast<size_t>(sz);
  s_joff  = 0;
  s_phase = Phase::JnlRead;
}

void stepJnlRead(TrendModel *m, int64_t monoMs)
{
  if (s_jbuf == nullptr) { // a pass of its own for the reservation
    s_jbuf = static_cast<uint8_t *>(heap_caps_malloc(s_jlen, MALLOC_CAP_SPIRAM));
    if (s_jbuf == nullptr) {
      s_reader.close();
      dropJournal(m, monoMs, "no PSRAM");
    }
    return;
  }
  size_t n = s_jlen - s_joff;
  if (n > TREND_CHUNK_BYTES) {
    n = TREND_CHUNK_BYTES;
  }
  if (s_reader.read(s_jbuf + s_joff, n) != n) {
    s_reader.close();
    dropJournal(m, monoMs, "short read");
    return;
  }
  s_joff += n;
  if (s_joff < s_jlen) {
    return;
  }
  s_reader.close();
  s_mergeStage = 0;
  s_phase      = Phase::Merge;
}

// Merge into a TEMPORARY ring (the live one is not touched until RestoreRun):
//   0 reserves and plans the snapshot, 1 restores it in slices,
//   2 applies the journal in slices, 3 serializes it back to a file image.
// So the restore into the live model (aligned by epoch, the live samples win...)
// is the usual one, on an image that already includes the journal.
void stepMerge(TrendModel *m, int64_t monoMs)
{
  switch (s_mergeStage) {
  case 0: {
    int64_t jnlLast = 0;
    if (!trend_jnl_last_sample_slot(s_jbuf, s_jlen, &jnlLast)) {
      dropJournal(m, monoMs, "no valid samples");
      return;
    }
    const int cap = m->store.capacity;
    s_mblock  = static_cast<int16_t *>(heap_caps_malloc(trend_store_bytes(cap), MALLOC_CAP_SPIRAM));
    s_mevents = static_cast<TrendEvents *>(heap_caps_malloc(sizeof(TrendEvents), MALLOC_CAP_SPIRAM));
    if (s_mblock == nullptr || s_mevents == nullptr) {
      dropJournal(m, monoMs, "no PSRAM for the merge");
      return;
    }
    trend_store_init(&s_mstore, s_mblock, cap);
    trend_events_init(s_mevents);
    // "Now" for the snapshot is the end of the journal: a snapshot older than
    // 24 h with a recent journal is not stale.
    trend_restore_begin(&s_mjob, s_rbuf, s_rlen, jnlLast, &s_mstore, s_mevents);
    s_mergeStage = 1;
    return;
  }
  case 1:
    if (trend_restore_step(&s_mjob) == TREND_JOB_MORE) {
      return;
    }
    if (s_mjob.result != TREND_RESTORE_OK) {
      // The snapshot is not valid: let the normal restore record it.
      dropJournal(m, monoMs, "snapshot not valid");
      return;
    }
    trend_jnl_apply_begin(&s_mapply, &s_mstore, s_mevents, s_jbuf, s_jlen, s_mjob.info.lastSlot);
    s_mergeStage = 2;
    return;
  case 2: {
    if (trend_jnl_apply_step(&s_mapply, kJnlApplyPerStep) == TREND_JOB_MORE) {
      return;
    }
    if (s_mapply.broken) {
      ESP_LOGW(TAG, "journal cut at record %d: what follows is ignored", s_mapply.applied);
    }
    s_jnlBroken     = s_mapply.broken;
    const size_t cap = trend_file_max_bytes(s_mstore.capacity);
    s_mimg = static_cast<uint8_t *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
    if (s_mimg == nullptr || !trend_ser_begin(&s_mser, &s_mstore, s_mevents, s_mimg, cap)) {
      dropJournal(m, monoMs, "the merge could not be serialized");
      return;
    }
    s_mergeStage = 3;
    return;
  }
  default: {
    const TrendJobStatus st = trend_ser_step(&s_mser);
    if (st == TREND_JOB_MORE) {
      return;
    }
    if (st != TREND_JOB_DONE) {
      dropJournal(m, monoMs, "serializer");
      return;
    }
    ESP_LOGI(TAG, "snapshot %u B + journal of %d records merged", static_cast<unsigned>(s_rlen),
             s_mapply.applied);
    // The merged image replaces the snapshot read. s_jlen is kept: it counts
    // the records of the journal for the compaction.
    heap_caps_free(s_rbuf);
    s_rbuf = s_mimg;
    s_rlen = trend_ser_size(&s_mser);
    s_mimg = nullptr;
    heap_caps_free(s_jbuf);
    heap_caps_free(s_mblock);
    heap_caps_free(s_mevents);
    s_jbuf    = nullptr;
    s_mblock  = nullptr;
    s_mevents = nullptr;
    beginLiveRestore(m, monoMs);
    return;
  }
  }
}

void stepRestore(TrendModel *m, int64_t monoMs, uint32_t nowMs, bool *changed)
{
  if (s_phase == Phase::RestoreRead) {
    if (s_rbuf == nullptr) { // a pass of its own for the reservation
      s_rbuf = static_cast<uint8_t *>(heap_caps_malloc(s_rlen, MALLOC_CAP_SPIRAM));
      if (s_rbuf == nullptr) {
        ESP_LOGW(TAG, "no PSRAM to read %u B: nothing restored", static_cast<unsigned>(s_rlen));
        freeRestore();
        s_phase = Phase::Idle;
        finishRestoreEmpty();
        return;
      }
      s_restoreStartMs = nowMs;
      s_restoreSteps   = 0;
      return;
    }
    size_t n = s_rlen - s_roff;
    if (n > TREND_CHUNK_BYTES) {
      n = TREND_CHUNK_BYTES;
    }
    if (s_reader.read(s_rbuf + s_roff, n) != n) {
      ESP_LOGW(TAG, "%s not read", kPath);
      freeRestore();
      s_phase = Phase::Idle;
      finishRestoreEmpty();
      return;
    }
    s_roff += n;
    if (s_roff >= s_rlen) {
      s_reader.close();
      startJnlRead(m, monoMs);
    }
    return;
  }
  if (s_phase == Phase::JnlRead) {
    stepJnlRead(m, monoMs);
    return;
  }
  if (s_phase == Phase::Merge) {
    s_restoreSteps++;
    stepMerge(m, monoMs);
    return;
  }
  // RestoreRun: one slice of CRC or of writing into the ring.
  s_restoreSteps++;
  if (trend_restore_step(&s_rjob) != TREND_JOB_MORE) {
    restoreFinished(m, nowMs, changed);
  }
}

// ----------------------------------------------------------------------- dump

void startDump(TrendModel *m, uint32_t nowMs)
{
  // Without a filesystem (deferred format pending) it is not a failure: it is
  // retried on the next pass without spending the period.
  if (!dispFsBegin()) {
    return;
  }
  const size_t cap = trend_file_max_bytes(m->store.capacity);
  if (s_stage == nullptr) {
    s_stage = static_cast<uint8_t *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
    if (s_stage == nullptr) {
      failDump(nowMs, "no PSRAM for the dump");
      return;
    }
    s_stageCap = cap;
  }
  if (!trend_ser_begin(&s_ser, &m->store, &m->events, s_stage, s_stageCap)) {
    failDump(nowMs, "nothing to serialize");
    return;
  }
  s_serSteps    = 0;
  s_serRestarts = 0;
  s_startMs     = nowMs;
  s_lockRequest.store(false);
  s_phase = Phase::DumpSerialize;
}

void stepSerialize(TrendModel *m, uint32_t nowMs)
{
  s_serSteps++;
  const TrendJobStatus st = trend_ser_step(&s_ser);
  if (st == TREND_JOB_MORE) {
    return;
  }
  if (st == TREND_JOB_RESTART) {
    // A sample came in (or the time corrected the axis) between slices.
    if (++s_serRestarts > kMaxSerRestarts ||
        !trend_ser_begin(&s_ser, &m->store, &m->events, s_stage, s_stageCap)) {
      failDump(nowMs, "the ring changes too fast");
    }
    return;
  }
  if (st != TREND_JOB_DONE) {
    failDump(nowMs, "serializer");
    return;
  }
  s_stageLen    = trend_ser_size(&s_ser);
  s_stageNewest = s_ser.last;
  s_stageShifts = m->clockShifts; // slot labels of this snapshot
  if (!s_writer.begin(kPath)) {
    failDump(nowMs, "the temporary file was not opened");
    return;
  }
  s_stageOff    = 0;
  s_lastChunkMs = nowMs - TREND_CHUNK_GAP_MS;
  s_phase       = Phase::DumpWrite; // the writing starts on the next pass
}

void stepWrite(const TrendPersistInput &in, uint32_t nowMs)
{
  if (!trend_chunk_due(nowMs, s_lastChunkMs)) {
    return;
  }
  const size_t left = s_stageLen - s_stageOff;
  const size_t n    = left < TREND_CHUNK_BYTES ? left : TREND_CHUNK_BYTES;
  s_lastChunkMs     = nowMs;
  if (s_writer.write(s_stage + s_stageOff, n) != n) {
    failDump(nowMs, "short write");
    return;
  }
  s_stageOff += n;
  if (s_stageOff < s_stageLen) {
    return;
  }

  const size_t total = s_stageLen;
  if (!s_writer.commit()) {
    failDump(nowMs, "rename");
    return;
  }
  freeStage();
  s_phase = Phase::Idle;
  trend_dump_done(&s_dump, nowMs, s_stageNewest);
  // The new snapshot holds everything: the journal is no longer needed. If
  // the removal fails (or a cut falls just before it), its records are
  // earlier than the snapshot and the restore ignores them
  // (trend_jnl_apply_*).
  if (dispFsFileSize(kJnlPath) >= 0 && !dispFsRemove(kJnlPath)) {
    ESP_LOGW(TAG, "%s not removed", kJnlPath);
  }
  writeWho(in.owner);
  s_diskInSync   = true;
  s_shiftsAtSync = s_stageShifts;
  s_jnlRecords   = 0;
  s_fsInfoDirty  = true;
  s_work.dumps++;
  s_work.snapshots++;
  s_work.last       = TrendPersistLast::Snapshot;
  s_work.last_bytes = static_cast<uint32_t>(total);
  s_work.last_ms    = nowMs - s_startMs;
  ESP_LOGI(TAG, "dump of %u B in %u ms (%d serialization slices, %u write chunks)",
           static_cast<unsigned>(total), static_cast<unsigned>(nowMs - s_startMs), s_serSteps,
           static_cast<unsigned>((total + TREND_CHUNK_BYTES - 1) / TREND_CHUNK_BYTES));
}

// Append to the journal in one single write of < 8 kB: the usual case every
// 30 min. If it is not possible (not in step with the disk, slots relabelled
// by the time, journal full or too many pending slots) it returns false and a
// full snapshot is due.
bool tryAppendJournal(const TrendPersistInput &in, uint32_t nowMs)
{
  TrendModel *m = in.model;
  if (!s_diskInSync || !s_dump.haveDumped || m->clockShifts != s_shiftsAtSync) {
    return false;
  }
  const int n = trend_jnl_pending_records(&m->store, &m->events, s_dump.lastDumpedSlot);
  if (n <= 0 || n > TREND_JNL_APPEND_MAX_RECORDS || s_jnlRecords + n > TREND_JNL_MAX_RECORDS) {
    return false;
  }
  if (!dispFsBegin()) {
    return true; // no filesystem: retried on the next pass
  }
  const size_t cap = static_cast<size_t>(n) * TREND_JNL_REC_BYTES;
  uint8_t *buf     = static_cast<uint8_t *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
  if (buf == nullptr) {
    return false;
  }
  const size_t len     = trend_jnl_build(&m->store, &m->events, s_dump.lastDumpedSlot, buf, cap);
  const int64_t newest = m->store.lastSlot;
  const int64_t t0     = esp_timer_get_time();
  const bool ok        = len == cap && dispFsAppend(kJnlPath, buf, len);
  heap_caps_free(buf);
  s_lockRequest.store(false);
  if (!ok) {
    // The journal may have been left with a half tail: let a snapshot replace
    // it on the next try.
    s_diskInSync = false;
    failDump(nowMs, "journal append");
    return true;
  }
  trend_dump_done(&s_dump, nowMs, newest);
  s_jnlRecords += n;
  if (!s_whoValid || s_whoOnDisk != in.owner) {
    writeWho(in.owner);
  }
  s_fsInfoDirty = true;
  const uint32_t ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
  s_work.dumps++;
  s_work.appends++;
  s_work.last       = TrendPersistLast::Append;
  s_work.last_bytes = static_cast<uint32_t>(len);
  s_work.last_ms    = ms;
  ESP_LOGI(TAG, "journal +%d records (%u B, %d in all) in %u ms", n, static_cast<unsigned>(len),
           s_jnlRecords, static_cast<unsigned>(ms));
  return true;
}

void abortDump()
{
  s_writer.abort(); // discards the .tmp
  freeStage();
  s_phase = Phase::Idle;
  s_work.aborts++;
  s_work.last   = TrendPersistLast::Aborted;
  s_fsInfoDirty = true;
  ESP_LOGI(TAG, "dump aborted: alarm present or link down; retried later");
}

void publish(bool ioAllowed)
{
  // Free space after a mount or a write; only with the I/O allowed (it walks
  // the filesystem).
  const bool mounted = dispFsMounted();
  if (mounted && !s_wasMounted) {
    s_fsInfoDirty = true;
  }
  s_wasMounted = mounted;
  if (s_fsInfoDirty && ioAllowed && s_phase == Phase::Idle) {
    size_t total = 0, used = 0;
    s_work.fs_info = dispFsInfo(&total, &used);
    s_work.fs_total = static_cast<uint32_t>(total);
    s_work.fs_used  = static_cast<uint32_t>(used);
    s_fsInfoDirty   = false;
  }
  s_work.phase            = phaseName(s_phase);
  s_work.fs_state         = static_cast<uint8_t>(dispFsState());
  s_work.io_allowed       = ioAllowed;
  s_work.jnl_records      = s_jnlRecords;
  s_work.purge_pending    = s_purgePending;
  s_work.rejected_pending = s_rejected;
  taskENTER_CRITICAL(&s_statusMux);
  s_status = s_work;
  taskEXIT_CRITICAL(&s_statusMux);
}

bool service(const TrendPersistInput &in, int64_t monoMs, uint32_t nowMs)
{
  TrendModel *m = in.model;
  if (m == nullptr || m->store.data == nullptr) {
    return false;
  }
  if (!s_dumpInit) {
    trend_dump_init(&s_dump, nowMs);
    s_dumpInit = true;
  }

  // DC: another baby took charge; the model was already emptied.
  if (s_babyChange.exchange(false)) {
    abandonForBabyChange();
  }

  // The removal of the files of the previous baby, as soon as the I/O is
  // allowed (a restart before it is covered by /trend.who).
  if (s_purgePending && in.io_allowed && s_phase == Phase::Idle) {
    // Nothing mounted (deferred format pending or failed): nothing on disk.
    if (!dispFsBegin() || purgeFiles()) {
      s_purgePending = false;
      if (s_purgeForBaby) {
        s_work.baby_purges++;
      }
      ESP_LOGI(TAG, "trend files removed (%s)",
               s_purgeForBaby ? "another baby took charge" : "files of another owner");
    }
    return false;
  }

  // Without the time the slots are monotonic: nothing is restored or dumped.
  if (!m->clock.synced) {
    return false;
  }

  // A3: single retry of a rejected file, when the clock is corrected.
  if (s_phase == Phase::Idle && s_rejected && !s_retried && m->clockShifts != s_shiftsAtReject) {
    s_retried           = true;
    s_restoreDone       = false;
    s_work.restore_done = false;
  }

  if (!in.io_allowed) {
    // A half-done dump is aborted cleanly; a restore pauses where it is.
    if (s_phase == Phase::DumpSerialize || s_phase == Phase::DumpWrite) {
      abortDump();
    }
    return false;
  }

  bool changed = false;
  switch (s_phase) {
  case Phase::Idle: {
    if (s_purgePending) {
      break; // removed above when the I/O allows it
    }
    if (!s_restoreDone) {
      // The files are checked against the first current state of the board.
      if (in.state_seen) {
        startRestore(in);
      }
      break;
    }
    const int force = s_benchForce.exchange(0);
    if (force != 0) {
      if (m->store.count > 0 && (force == 2 || !tryAppendJournal(in, nowMs))) {
        startDump(m, nowMs);
      }
      break;
    }
    if (!trend_dump_blocked_by_rejected_file(s_rejected, s_rejectedAtMs, nowMs) &&
        trend_dump_due(&s_dump, true, m->store.count > 0, trend_model_newest_slot(m), nowMs,
                       s_lockRequest.load())) {
      if (!tryAppendJournal(in, nowMs)) {
        startDump(m, nowMs);
      }
    }
    break;
  }
  case Phase::RestoreRead:
  case Phase::JnlRead:
  case Phase::Merge:
  case Phase::RestoreRun:
    stepRestore(m, monoMs, nowMs, &changed);
    break;
  case Phase::DumpSerialize:
    stepSerialize(m, nowMs);
    break;
  case Phase::DumpWrite:
    stepWrite(in, nowMs);
    break;
  }
  return changed;
}

} // namespace

bool TrendPersist_Service(const TrendPersistInput &in, int64_t mono_ms, uint32_t now_ms)
{
  const bool changed = service(in, mono_ms, now_ms);
  publish(in.io_allowed);
  return changed;
}

void TrendPersist_RequestDumpOnLock(void)
{
  s_lockRequest.store(true);
}

void TrendPersist_NoteBabyChange(void)
{
  s_babyChange.store(true);
}

void TrendPersist_Status(TrendPersistStatus *out)
{
  taskENTER_CRITICAL(&s_statusMux);
  *out = s_status;
  taskEXIT_CRITICAL(&s_statusMux);
  if (out->phase == nullptr) {
    out->phase = "idle";
  }
}

const char *TrendPersist_LastName(TrendPersistLast last)
{
  switch (last) {
  case TrendPersistLast::None: return "none";
  case TrendPersistLast::Append: return "append";
  case TrendPersistLast::Snapshot: return "snapshot";
  case TrendPersistLast::Failed: return "failed";
  case TrendPersistLast::Aborted: return "aborted";
  case TrendPersistLast::Abandoned: return "abandoned";
  }
  return "?";
}

bool TrendPersist_BenchDump(bool full)
{
  TrendPersistStatus st;
  TrendPersist_Status(&st);
  // A rejected file waiting for its grace is not overwritten from the bench
  // either.
  if (!st.io_allowed || !st.restore_done || st.purge_pending || st.rejected_pending) {
    return false;
  }
  s_benchForce.store(full ? 2 : 1);
  return true;
}
