/*
 * The files of the baby profiles on the motherBoard: LittleFS in the
 * partition labelled "spiffs", the same one, with the same on-disk format, as
 * the current firmware (Arduino's LittleFS is this same esp_littlefs).
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "baby_fs.h"

struct BabyFilesInfo {
  bool mounted;
  bool formatted; // the partition held no filesystem and was formatted now
  uint32_t total_bytes;
  uint32_t used_bytes;
};

// Mounts the filesystem. If it cannot be mounted it is formatted, as the
// current firmware does (LittleFS.begin(true)): whatever history it held is
// lost, and the log says so at error level. false if there is no filesystem
// even after that: the profiles then live in NVS only, without history or
// weight curves.
bool babyFilesMount(void);

// Total and used bytes are read again on each call.
BabyFilesInfo babyFilesInfo(void);

class LittleFsBabyFs : public BabyFs {
public:
  bool exists(const char *path) override;
  int open(const char *path, Mode mode) override;
  bool readAt(int file, uint32_t offset, void *buf, size_t len) override;
  bool writeAt(int file, uint32_t offset, const void *buf, size_t len) override;
  uint32_t size(int file) override;
  bool close(int file) override;
  bool remove(const char *path) override;
  bool rename(const char *from, const char *to) override;
  bool mkdir(const char *path) override;
  int list(const char *dir, ListFn visit, void *ctx) override;
};
