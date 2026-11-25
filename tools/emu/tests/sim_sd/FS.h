#pragma once
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <sys/stat.h>
#include "persistence_fault.h"

#ifdef _MSC_VER
#define S_ISREG(mode) (((mode) & _S_IFMT) == _S_IFREG)
#define S_ISDIR(mode) (((mode) & _S_IFMT) == _S_IFDIR)
#endif

namespace SimSd {
inline std::string root;
inline const char *failOpen = nullptr;
inline const char *shortRead = nullptr;
inline const char *shortWrite = nullptr;
inline size_t shortReadOffset = 0;
inline size_t bytesRequested = 0;
inline const char *failRename = nullptr;
inline const char *failRemove = nullptr;
inline bool failDirectoryRead = false;
inline uint64_t usedBytes = 0;
inline size_t writeAttempts = 0;
inline bool matches(const char *fault, const std::string &path) { return fault && path == fault; }
}

constexpr const char *FILE_READ = "rb";
constexpr const char *FILE_WRITE = "wb";

class File {
public:
  File() = default;
  File(FILE *handle, const char *path) : handle(handle), path(path) {}
  File(File &&other) noexcept : handle(std::exchange(other.handle, nullptr)), path(std::move(other.path)) {}
  ~File() { close(); }
  explicit operator bool() const { return handle != nullptr; }
  size_t read(uint8_t *buffer, size_t size) {
    SimSd::bytesRequested += size;
    if (size && SimSd::matches(SimSd::shortRead, path) &&
        (size_t)std::ftell(handle) == SimSd::shortReadOffset)
      size--;
    return std::fread(buffer, 1, size, handle);
  }
  size_t write(const uint8_t *buffer, size_t size) {
    if (size && SimSd::matches(SimSd::shortWrite, path)) --size;
    const size_t wrote = std::fwrite(buffer, 1, size, handle);
    if (wrote) observePersistence("fileWrite", path.c_str());
    return wrote;
  }
  void flush() {
    if (std::fflush(handle) == 0) observePersistence("flush", path.c_str());
  }
  void close() { if (handle) std::fclose(std::exchange(handle, nullptr)); }
  bool isDirectory() const { return std::filesystem::is_directory(SimSd::root + path); }
  size_t size() const { return (size_t)std::filesystem::file_size(SimSd::root + path); }
  bool seek(size_t offset) { return std::fseek(handle, (long)offset, SEEK_SET) == 0; }
private:
  FILE *handle = nullptr;
  std::string path;
};
