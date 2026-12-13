/*
 * BabyFs on memory. Files are byte vectors by path; a directory exists once
 * it is made. Knobs to make it fail, and counters of what was asked of it.
 */
#pragma once

#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "baby_fs.h"

class FakeBabyFs : public BabyFs {
public:
  std::map<std::string, std::vector<uint8_t>> files;
  std::set<std::string> dirs;
  bool fail_open  = false; // no file can be opened
  bool fail_write = false; // every write fails
  int opens = 0, closes = 0, writes = 0, removes = 0;

  // ---- For the tests ----
  bool has(const std::string &path) const { return files.count(path) != 0; }
  size_t sizeOf(const std::string &path) const { return files.at(path).size(); }
  int openHandles() const { return opens - closes; }
  int countIn(const std::string &dir) const
  {
    int n = 0;
    for (const auto &f : files) {
      n += inDir(f.first, dir) ? 1 : 0;
    }
    return n;
  }

  // ---- BabyFs ----
  bool exists(const char *path) override { return files.count(path) != 0 || dirs.count(path) != 0; }

  int open(const char *path, Mode mode) override
  {
    if (fail_open) {
      return -1;
    }
    if (mode == Mode::Create) {
      // As LittleFS: no file in a directory that does not exist.
      const std::string p(path);
      const size_t slash = p.rfind('/');
      if (slash != 0 && slash != std::string::npos && dirs.count(p.substr(0, slash)) == 0) {
        return -1;
      }
      files[path].clear();
    } else if (files.count(path) == 0) {
      return -1;
    }
    handles_.push_back(path);
    ++opens;
    return static_cast<int>(handles_.size()) - 1;
  }

  bool readAt(int file, uint32_t offset, void *buf, size_t len) override
  {
    const std::vector<uint8_t> &b = files.at(handles_.at(file));
    if (offset + len > b.size()) {
      return false;
    }
    std::memcpy(buf, b.data() + offset, len);
    return true;
  }

  bool writeAt(int file, uint32_t offset, const void *buf, size_t len) override
  {
    ++writes;
    if (fail_write) {
      return false;
    }
    std::vector<uint8_t> &b = files.at(handles_.at(file));
    if (b.size() < offset + len) {
      b.resize(offset + len, 0);
    }
    std::memcpy(b.data() + offset, buf, len);
    return true;
  }

  uint32_t size(int file) override { return static_cast<uint32_t>(files.at(handles_.at(file)).size()); }

  bool close(int) override
  {
    ++closes;
    return !fail_write;
  }

  bool remove(const char *path) override
  {
    ++removes;
    return files.erase(path) != 0;
  }

  bool rename(const char *from, const char *to) override
  {
    auto it = files.find(from);
    if (it == files.end()) {
      return false;
    }
    files[to] = it->second;
    files.erase(from);
    return true;
  }

  bool mkdir(const char *path) override
  {
    dirs.insert(path);
    return true;
  }

  int list(const char *dir, ListFn visit, void *ctx) override
  {
    if (dirs.count(dir) == 0) {
      return -1;
    }
    // A copy of the names: the test of the store deletes between two listings.
    std::vector<std::pair<std::string, uint32_t>> names;
    for (const auto &f : files) {
      if (inDir(f.first, dir)) {
        names.emplace_back(f.first.substr(std::strlen(dir) + 1), static_cast<uint32_t>(f.second.size()));
      }
    }
    int n = 0;
    for (const auto &e : names) {
      ++n;
      if (!visit(ctx, e.first.c_str(), e.second)) {
        break;
      }
    }
    return n;
  }

private:
  static bool inDir(const std::string &path, const std::string &dir)
  {
    return path.size() > dir.size() + 1 && path.compare(0, dir.size(), dir) == 0 &&
           path[dir.size()] == '/' && path.find('/', dir.size() + 1) == std::string::npos;
  }

  std::vector<std::string> handles_;
};
