#include "system/disp_fs.h"

#include <cstring>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"

#include "drivers/lcd_panel.h"

namespace {

const char *const TAG = "DISPFS";

const char *const kPartitionLabel = "spiffs";
const char *const kBasePath       = "/littlefs";
constexpr size_t kFullPathMax     = 80;

// Deferred format: ranges of 64 kB, at least 100 ms apart (each one stops the
// flash cache for a while; between them the refresh, the alarm sound and the
// UART must breathe). As hmi_fs_format.h of the current firmware.
constexpr uint32_t kEraseRangeBytes = 64u * 1024u;
constexpr uint32_t kEraseGapMs      = 100;

bool s_mounted        = false;
DispFsState s_state   = DispFsState::Unmounted;
const esp_partition_t *s_part = nullptr;
uint32_t s_erase_next  = 0;
uint32_t s_last_step_ms = 0;
int64_t s_format_t0_us = 0;
int64_t s_erase_us     = 0;

bool fullPath(const char *path, char *out, size_t cap)
{
  if (path == nullptr || path[0] != '/') {
    return false;
  }
  const int n = snprintf(out, cap, "%s%s", kBasePath, path);
  return n > 0 && static_cast<size_t>(n) < cap;
}

size_t internalFree() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }

bool tryMount(bool format_if_failed)
{
  const size_t heap_before   = internalFree();
  const int64_t t0           = esp_timer_get_time();
  esp_vfs_littlefs_conf_t conf = {};
  conf.base_path              = kBasePath;
  conf.partition_label        = kPartitionLabel;
  conf.format_if_mount_failed = format_if_failed;
  if (esp_vfs_littlefs_register(&conf) != ESP_OK) {
    return false;
  }
  // esp_littlefs takes the number of blocks from the superblock on the disk.
  // An image made for a larger partition would mount, and littlefs would one
  // day write past the end of the partition: such an image is not valid here.
  // The size is the one of the partition table in the flash, which on a
  // display flashed long ago may not be partitions/hmi_16mb_ota.csv (the
  // bench display: 8 MB at 0x610000), hence the log line.
  size_t total = 0;
  size_t used  = 0;
  const esp_partition_t *part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartitionLabel);
  if (part == nullptr || esp_littlefs_info(kPartitionLabel, &total, &used) != ESP_OK ||
      total > part->size) {
    ESP_LOGW(TAG, "LittleFS image of %u bytes in a partition of %u bytes: not valid",
             static_cast<unsigned>(total), part != nullptr ? static_cast<unsigned>(part->size) : 0u);
    esp_vfs_littlefs_unregister(kPartitionLabel);
    return false;
  }
  s_mounted = true;
  s_state   = DispFsState::Mounted;
  ESP_LOGI(TAG, "LittleFS of %u kB mounted at 0x%lx (partition of %u kB) in %lld ms; internal heap %u -> %u B",
           static_cast<unsigned>(total / 1024), static_cast<unsigned long>(part->address),
           static_cast<unsigned>(part->size / 1024),
           static_cast<long long>((esp_timer_get_time() - t0) / 1000),
           static_cast<unsigned>(heap_before), static_cast<unsigned>(internalFree()));
  return true;
}

void giveUp(const char *why)
{
  s_state = DispFsState::Failed;
  ESP_LOGE(TAG, "deferred format failed (%s): no persistence", why);
}

} // namespace

bool dispFsBegin(void)
{
  if (s_mounted) {
    return true;
  }
  // NeedsFormat, Formatting, Failed: no new try (each failed one writes errors
  // in the log of the VFS), and never a format here.
  if (s_state != DispFsState::Unmounted) {
    return false;
  }
  if (tryMount(false)) {
    return true;
  }
  s_state = DispFsState::NeedsFormat;
  ESP_LOGW(TAG,
           "partition \"%s\" holds no valid LittleFS image: deferred format (no active "
           "alarm, link alive); no persistence until then",
           kPartitionLabel);
  return false;
}

DispFsState dispFsState(void) { return s_state; }

void dispFsService(bool io_allowed, uint32_t now_ms)
{
  if (s_state != DispFsState::NeedsFormat && s_state != DispFsState::Formatting) {
    return;
  }
  if (!io_allowed) {
    return; // paused: neither starts nor goes on
  }
  if (s_state == DispFsState::NeedsFormat) {
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY,
                                      kPartitionLabel);
    if (s_part == nullptr) {
      giveUp("no partition");
      return;
    }
    s_erase_next    = 0;
    s_last_step_ms  = now_ms - kEraseGapMs; // the first range at once
    s_format_t0_us  = esp_timer_get_time();
    s_erase_us      = 0;
    s_state         = DispFsState::Formatting;
    ESP_LOGI(TAG, "deferred format: %u ranges of %u kB",
             static_cast<unsigned>((s_part->size + kEraseRangeBytes - 1) / kEraseRangeBytes),
             static_cast<unsigned>(kEraseRangeBytes / 1024u));
    return;
  }
  if (now_ms - s_last_step_ms < kEraseGapMs) {
    return;
  }
  if (s_erase_next < s_part->size) {
    // From offset 0, where the superblocks live: a cut halfway leaves the
    // partition with no image and the next start begins the format again.
    const uint32_t len = (s_part->size - s_erase_next < kEraseRangeBytes)
                             ? s_part->size - s_erase_next
                             : kEraseRangeBytes;
    s_last_step_ms   = now_ms;
    const int64_t t0 = esp_timer_get_time();
    if (esp_partition_erase_range(s_part, s_erase_next, len) != ESP_OK) {
      giveUp("erase of a range");
      return;
    }
    s_erase_us += esp_timer_get_time() - t0;
    s_erase_next += len;
    lcdPanelRequestRestart();
    return;
  }
  // All erased: the mount with format only writes the superblocks.
  const int64_t tf = esp_timer_get_time();
  const bool ok    = tryMount(true);
  lcdPanelRequestRestart();
  if (!ok) {
    giveUp("mount after the format");
    return;
  }
  ESP_LOGI(TAG, "deferred format done in %lld ms (erase %lld ms, format and mount %lld ms)",
           static_cast<long long>((esp_timer_get_time() - s_format_t0_us) / 1000),
           static_cast<long long>(s_erase_us / 1000),
           static_cast<long long>((esp_timer_get_time() - tf) / 1000));
}

bool dispFsMounted(void) { return s_mounted; }

bool dispFsInfo(size_t *total, size_t *used)
{
  if (!s_mounted) {
    return false;
  }
  size_t t = 0;
  size_t u = 0;
  if (esp_littlefs_info(kPartitionLabel, &t, &u) != ESP_OK) {
    return false;
  }
  if (total != nullptr) {
    *total = t;
  }
  if (used != nullptr) {
    *used = u;
  }
  return true;
}

int32_t dispFsFileSize(const char *path)
{
  char full[kFullPathMax];
  if (!s_mounted || !fullPath(path, full, sizeof(full))) {
    return -1;
  }
  struct stat st = {};
  if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
    return -1;
  }
  return static_cast<int32_t>(st.st_size);
}

bool dispFsReadAll(const char *path, uint8_t *buf, size_t cap, size_t *out_len)
{
  if (out_len != nullptr) {
    *out_len = 0;
  }
  if (buf == nullptr) {
    return false;
  }
  DispFsReader r;
  const int32_t size = r.open(path);
  if (size < 0 || static_cast<size_t>(size) > cap) {
    return false;
  }
  const size_t got = r.read(buf, static_cast<size_t>(size));
  if (got != static_cast<size_t>(size)) {
    return false;
  }
  if (out_len != nullptr) {
    *out_len = got;
  }
  return true;
}

bool dispFsRemove(const char *path)
{
  char full[kFullPathMax];
  if (!s_mounted || !fullPath(path, full, sizeof(full))) {
    return false;
  }
  const bool ok = remove(full) == 0;
  lcdPanelRequestRestart();
  return ok;
}

bool dispFsAppend(const char *path, const uint8_t *data, size_t len)
{
  char full[kFullPathMax];
  if (!s_mounted || data == nullptr || !fullPath(path, full, sizeof(full))) {
    return false;
  }
  FILE *f = fopen(full, "ab");
  if (f == nullptr) {
    ESP_LOGE(TAG, "%s not opened to append", path);
    return false;
  }
  const size_t w = fwrite(data, 1, len, f);
  const bool closed = fclose(f) == 0; // what was appended becomes visible here
  lcdPanelRequestRestart();
  return w == len && closed;
}

int32_t DispFsReader::open(const char *path)
{
  close();
  const int32_t size = dispFsFileSize(path); // also: mounted, path valid
  if (size < 0) {
    return -1;
  }
  char full[kFullPathMax];
  fullPath(path, full, sizeof(full));
  f_ = fopen(full, "rb");
  return f_ != nullptr ? size : -1;
}

size_t DispFsReader::read(uint8_t *buf, size_t n)
{
  if (f_ == nullptr || buf == nullptr) {
    return 0;
  }
  return fread(buf, 1, n, f_);
}

void DispFsReader::close(void)
{
  if (f_ != nullptr) {
    fclose(f_);
    f_ = nullptr;
  }
}

bool DispFsAtomicWriter::begin(const char *path)
{
  abort();
  if (!s_mounted || !fullPath(path, path_, sizeof(path_))) {
    return false;
  }
  const int n = snprintf(tmp_, sizeof(tmp_), "%s.tmp", path_);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(tmp_)) {
    return false;
  }
  f_ = fopen(tmp_, "wb"); // "w" truncates an orphan .tmp left by a cut
  if (f_ == nullptr) {
    ESP_LOGE(TAG, "%s not opened", tmp_);
    return false;
  }
  return true;
}

size_t DispFsAtomicWriter::write(const uint8_t *data, size_t n)
{
  if (f_ == nullptr || data == nullptr) {
    return 0;
  }
  const size_t w = fwrite(data, 1, n, f_);
  fflush(f_);
  lcdPanelRequestRestart();
  return w;
}

bool DispFsAtomicWriter::commit(void)
{
  if (f_ == nullptr) {
    return false;
  }
  const bool closed = fclose(f_) == 0;
  f_                = nullptr;
  lcdPanelRequestRestart(); // the close and the rename write flash
  if (!closed) {
    remove(tmp_);
    return false;
  }
  // esp_littlefs renames over an existing target atomically.
  if (rename(tmp_, path_) == 0) {
    return true;
  }
  ESP_LOGW(TAG, "rename %s -> %s failed; again after removing the target", tmp_, path_);
  remove(path_);
  if (rename(tmp_, path_) == 0) {
    return true;
  }
  ESP_LOGE(TAG, "rename %s -> %s failed", tmp_, path_);
  return false;
}

void DispFsAtomicWriter::abort(void)
{
  if (f_ != nullptr) {
    fclose(f_);
    f_ = nullptr;
    if (s_mounted) {
      remove(tmp_);
    }
  }
}

bool dispFsWriteAtomic(const char *path, const uint8_t *data, size_t len)
{
  DispFsAtomicWriter w;
  if (!w.begin(path)) {
    return false;
  }
  if (len > 0 && w.write(data, len) != len) {
    w.abort();
    return false;
  }
  return w.commit();
}
