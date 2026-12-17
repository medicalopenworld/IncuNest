#include "modules/baby/baby_files.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"

namespace {

const char *TAG = "BABYFS";

// Label and mount point of Arduino's LittleFS in the current firmware.
const char kPartitionLabel[] = "spiffs";
const char kBasePath[]       = "/littlefs";
constexpr size_t kFullPathMax = 112;

bool s_mounted   = false;
bool s_formatted = false;

// "/weight_active/7.bin" -> "/littlefs/weight_active/7.bin". false if it does not fit.
bool fullPath(char *out, const char *path)
{
  const int n = snprintf(out, kFullPathMax, "%s%s", kBasePath, path);
  return n > 0 && static_cast<size_t>(n) < kFullPathMax;
}

} // namespace

bool babyFilesMount(void)
{
  if (s_mounted) {
    return true;
  }
  esp_vfs_littlefs_conf_t conf = {};
  conf.base_path               = kBasePath;
  conf.partition_label         = kPartitionLabel;
  // First without formatting, to know (and say) when a format happens.
  conf.format_if_mount_failed = false;
  esp_err_t err               = esp_vfs_littlefs_register(&conf);
  if (err != ESP_OK) {
    if (esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY,
                                 kPartitionLabel) == nullptr) {
      ESP_LOGE(TAG, "no partition \"%s\": baby history and weight curves not available",
               kPartitionLabel);
      return false;
    }
    ESP_LOGE(TAG, "the filesystem cannot be mounted (%s): FORMATTING it. Any baby history and "
                  "weight curve it held is lost",
             esp_err_to_name(err));
    conf.format_if_mount_failed = true;
    err                         = esp_vfs_littlefs_register(&conf);
    s_formatted                 = (err == ESP_OK);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no filesystem even after formatting (%s): baby history and weight curves "
                  "not available",
             esp_err_to_name(err));
    return false;
  }
  s_mounted = true;
  const BabyFilesInfo info = babyFilesInfo();
  ESP_LOGI(TAG, "filesystem mounted%s: %lu of %lu bytes used", s_formatted ? " (just formatted)" : "",
           static_cast<unsigned long>(info.used_bytes), static_cast<unsigned long>(info.total_bytes));
  return true;
}

BabyFilesInfo babyFilesInfo(void)
{
  BabyFilesInfo info = {s_mounted, s_formatted, 0, 0};
  if (s_mounted) {
    size_t total = 0, used = 0;
    if (esp_littlefs_info(kPartitionLabel, &total, &used) == ESP_OK) {
      info.total_bytes = static_cast<uint32_t>(total);
      info.used_bytes  = static_cast<uint32_t>(used);
    }
  }
  return info;
}

bool LittleFsBabyFs::exists(const char *path)
{
  char full[kFullPathMax];
  struct stat st;
  return s_mounted && fullPath(full, path) && stat(full, &st) == 0;
}

int LittleFsBabyFs::open(const char *path, Mode mode)
{
  char full[kFullPathMax];
  if (!s_mounted || !fullPath(full, path)) {
    return -1;
  }
  int flags = O_RDONLY;
  if (mode == Mode::Update) {
    flags = O_RDWR;
  } else if (mode == Mode::Create) {
    flags = O_RDWR | O_CREAT | O_TRUNC;
  }
  return ::open(full, flags, 0666);
}

bool LittleFsBabyFs::readAt(int file, uint32_t offset, void *buf, size_t len)
{
  if (lseek(file, static_cast<off_t>(offset), SEEK_SET) < 0) {
    return false;
  }
  size_t done = 0;
  while (done < len) {
    const ssize_t n = ::read(file, static_cast<uint8_t *>(buf) + done, len - done);
    if (n <= 0) {
      return false; // error, or the file ends before the whole length
    }
    done += static_cast<size_t>(n);
  }
  return true;
}

bool LittleFsBabyFs::writeAt(int file, uint32_t offset, const void *buf, size_t len)
{
  if (lseek(file, static_cast<off_t>(offset), SEEK_SET) < 0) {
    return false;
  }
  size_t done = 0;
  while (done < len) {
    const ssize_t n = ::write(file, static_cast<const uint8_t *>(buf) + done, len - done);
    if (n <= 0) {
      return false;
    }
    done += static_cast<size_t>(n);
  }
  return true;
}

uint32_t LittleFsBabyFs::size(int file)
{
  const off_t end = lseek(file, 0, SEEK_END);
  return (end < 0) ? 0 : static_cast<uint32_t>(end);
}

bool LittleFsBabyFs::close(int file)
{
  return ::close(file) == 0;
}

bool LittleFsBabyFs::remove(const char *path)
{
  char full[kFullPathMax];
  return s_mounted && fullPath(full, path) && unlink(full) == 0;
}

bool LittleFsBabyFs::rename(const char *from, const char *to)
{
  char a[kFullPathMax];
  char b[kFullPathMax];
  return s_mounted && fullPath(a, from) && fullPath(b, to) && ::rename(a, b) == 0;
}

bool LittleFsBabyFs::mkdir(const char *path)
{
  char full[kFullPathMax];
  if (!s_mounted || !fullPath(full, path)) {
    return false;
  }
  return ::mkdir(full, 0777) == 0 || errno == EEXIST;
}

int LittleFsBabyFs::list(const char *dir, ListFn visit, void *ctx)
{
  char full[kFullPathMax];
  if (!s_mounted || !fullPath(full, dir)) {
    return -1;
  }
  DIR *d = opendir(full);
  if (d == nullptr) {
    return -1;
  }
  int n = 0;
  for (struct dirent *e = readdir(d); e != nullptr; e = readdir(d)) {
    if (e->d_type != DT_REG) {
      continue;
    }
    char file[kFullPathMax];
    struct stat st;
    const int len = snprintf(file, sizeof(file), "%s/%s", full, e->d_name);
    uint32_t bytes = 0;
    if (len > 0 && static_cast<size_t>(len) < sizeof(file) && stat(file, &st) == 0) {
      bytes = static_cast<uint32_t>(st.st_size);
    }
    ++n;
    if (!visit(ctx, e->d_name, bytes)) {
      break;
    }
  }
  closedir(d);
  return n;
}
