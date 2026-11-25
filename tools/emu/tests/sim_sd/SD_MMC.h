#pragma once
#include "FS.h"

constexpr uint8_t CARD_NONE = 0;

struct SimSdCard {
  const char *mountpoint() const { return SimSd::root.empty() ? nullptr : SimSd::root.c_str(); }
  uint8_t cardType() const { return mountpoint() ? 1 : CARD_NONE; }
  uint64_t totalBytes() const { return 65536; }
  uint64_t usedBytes() const { return SimSd::usedBytes; }
  bool exists(const char *path) const { return std::filesystem::exists(SimSd::root + path); }
  File open(const char *path, const char *mode) {
    if (std::strcmp(mode, FILE_READ)) ++SimSd::writeAttempts;
    if (SimSd::matches(SimSd::failOpen, path)) return {};
    File file(std::fopen((SimSd::root + path).c_str(), mode), path);
    if (file && std::strcmp(mode, FILE_READ)) observePersistence("create", path);
    return file;
  }
  bool mkdir(const char *path) {
    ++SimSd::writeAttempts;
    std::error_code error;
    const bool created = std::filesystem::create_directory(SimSd::root + path, error);
    if (created) observePersistence("mkdir", path);
    return created;
  }
  bool remove(const char *path) {
    ++SimSd::writeAttempts;
    if (SimSd::matches(SimSd::failRemove, path) || std::remove((SimSd::root + path).c_str()) != 0)
      return false;
    observePersistence("remove", path);
    return true;
  }
  bool rename(const char *from, const char *to) {
    ++SimSd::writeAttempts;
    std::error_code error;
    if (SimSd::matches(SimSd::failRename, from) ||
        std::filesystem::exists(SimSd::root + to, error) || error)
      return false;
    std::filesystem::rename(SimSd::root + from, SimSd::root + to, error);
    if (error) return false;
    observePersistence("rename", from);
    return true;
  }
  bool rmdir(const char *path) {
    ++SimSd::writeAttempts;
    std::error_code error;
    if (SimSd::matches(SimSd::failRemove, path) ||
        !std::filesystem::remove(SimSd::root + path, error) || error) return false;
    observePersistence("rmdir", path); return true;
  }
};
inline SimSdCard SD_MMC;
