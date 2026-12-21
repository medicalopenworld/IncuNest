/*
 * Filesystem of the display: LittleFS on the partition labelled "spiffs"
 * (partitions/hmi_16mb_ota.csv, 0xA10000, about 5.9 MB), the same partition
 * and on-disk version (2.1) as the current display firmware, so a display
 * keeps its files when it goes from one firmware to the other.
 *
 * Ported from Firmware/Display_HMI/src/modules/storage/hmi_fs.h (Arduino
 * LittleFS) to esp_littlefs and stdio, stage D7b.
 *
 * RULES OF USE
 *  - Never with the LVGL lock taken: every call is flash I/O.
 *  - Mount from the loop of the UI task, after the RGB panel has its bounce
 *    buffers: the mount takes internal heap and must not compete with them.
 *  - A write to the flash stops the cache, and the PSRAM shares its bus: the
 *    transfer to the panel can lose a refill. Every write asks the panel for a
 *    restart in time (lcdPanelRequestRestart). Large files go in pieces of a
 *    block (4 kB) with room between them (DispFsAtomicWriter).
 *  - Not reentrant between tasks: only the UI task calls it.
 *  - Paths are absolute inside the filesystem ("/trend.bin").
 *
 * The mount NEVER formats on the spot: a partition with no valid image (new,
 * or an old SPIFFS image) would be erased in one go and leave the UI task
 * stopped for tens of seconds, with no alarm banner and no alarm sound. It is
 * erased instead in ranges of 64 kB, one per pass and 100 ms apart, only with
 * no active alarm and the link alive (dispFsService), then formatted and
 * mounted. Until then the users of the filesystem work in RAM only.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// Tries to mount, without formatting. Idempotent. false while there is no
// valid image (see dispFsService).
bool dispFsBegin(void);

enum class DispFsState : uint8_t {
  Unmounted,   // not tried yet
  Mounted,
  NeedsFormat, // no valid image; deferred format pending
  Formatting,  // erasing by ranges / formatting
  Failed,      // the format failed: no persistence for this session
};
DispFsState dispFsState(void);

// One step of the deferred format when due. Every pass of the UI task,
// outside the LVGL lock. `io_allowed`: no active alarm and the link alive.
void dispFsService(bool io_allowed, uint32_t now_ms);

bool dispFsMounted(void);
bool dispFsInfo(size_t *total, size_t *used);

// Size of a file, or -1 if it does not exist or nothing is mounted.
int32_t dispFsFileSize(const char *path);

// Reads the whole file into `buf`. false if it does not exist, does not fit
// or the read comes short.
bool dispFsReadAll(const char *path, uint8_t *buf, size_t cap, size_t *out_len);

bool dispFsRemove(const char *path);

// Appends `len` bytes to `path` (created if missing) and closes, in one go.
// For small appends (the journal of the trend, < 8 kB): LittleFS makes what
// was appended visible only on close, so a power cut halfway leaves the file
// as it was.
bool dispFsAppend(const char *path, const uint8_t *data, size_t len);

// Incremental read of a file (not 100 kB at once).
class DispFsReader {
public:
  DispFsReader() = default;
  ~DispFsReader() { close(); }
  DispFsReader(const DispFsReader &)            = delete;
  DispFsReader &operator=(const DispFsReader &) = delete;

  // Size of the file, or -1 if it does not exist.
  int32_t open(const char *path);
  // Bytes read, 0 at the end or on error.
  size_t read(uint8_t *buf, size_t n);
  void close(void);
  bool isOpen(void) const { return f_ != nullptr; }

private:
  FILE *f_ = nullptr;
};

// Atomic, incremental write: into `path`.tmp, renamed over `path` only by
// commit(). A power cut halfway leaves the previous file whole and at most an
// orphan .tmp, truncated by the next begin().
class DispFsAtomicWriter {
public:
  DispFsAtomicWriter() = default;
  ~DispFsAtomicWriter() { abort(); }
  DispFsAtomicWriter(const DispFsAtomicWriter &)            = delete;
  DispFsAtomicWriter &operator=(const DispFsAtomicWriter &) = delete;

  bool begin(const char *path);
  // Bytes written (fewer than n: failure).
  size_t write(const uint8_t *data, size_t n);
  // Closes and renames over the target. false if something failed (the old
  // target is kept if the rename did not happen).
  bool commit(void);
  // Closes and removes the temporary file. Idempotent.
  void abort(void);
  bool isOpen(void) const { return f_ != nullptr; }

private:
  static constexpr size_t kPathMax = 64;
  FILE *f_           = nullptr;
  char path_[kPathMax] = {};
  char tmp_[kPathMax]  = {};
};

// Atomic write in one go (blocks while it lasts): small data only.
bool dispFsWriteAtomic(const char *path, const uint8_t *data, size_t len);
