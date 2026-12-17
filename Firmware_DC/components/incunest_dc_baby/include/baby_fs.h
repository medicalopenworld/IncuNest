/*
 * The files the baby profiles are kept in, as the store sees them: a few
 * operations on paths of one filesystem. On the motherBoard it is LittleFS in
 * the partition labelled "spiffs" (modules/baby/baby_files.cpp); in the host
 * tests it is memory.
 */
#pragma once

#include <cstddef>
#include <cstdint>

class BabyFs {
public:
  enum class Mode {
    Read,   // the file must exist
    Update, // read and write; the file must exist
    Create, // read and write; created, or emptied if it was there
  };

  // One regular file of a directory: its name without the directory, and its
  // size. Return false to stop the listing.
  using ListFn = bool (*)(void *ctx, const char *name, uint32_t bytes);

  virtual ~BabyFs() = default;

  virtual bool exists(const char *path) = 0;
  // A handle, 0 or more; -1 if the file cannot be opened.
  virtual int open(const char *path, Mode mode) = 0;
  // true only if the whole length was read / written.
  virtual bool readAt(int file, uint32_t offset, void *buf, size_t len)        = 0;
  virtual bool writeAt(int file, uint32_t offset, const void *buf, size_t len) = 0;
  virtual uint32_t size(int file) = 0;
  // false if what was written could not be committed.
  virtual bool close(int file) = 0;

  virtual bool remove(const char *path)                   = 0;
  virtual bool rename(const char *from, const char *to)   = 0;
  virtual bool mkdir(const char *path)                    = 0; // true also if it was there
  // The number of files visited; -1 if there is no such directory.
  virtual int list(const char *dir, ListFn visit, void *ctx) = 0;
};
