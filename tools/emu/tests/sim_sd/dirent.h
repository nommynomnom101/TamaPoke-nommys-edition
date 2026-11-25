#pragma once
#include "FS.h"
#include <cerrno>
#include <cstdio>

// Drive the firmware's directory loop on Windows and Unix, with injectable
// errors that the host filesystem would otherwise rarely produce.
struct dirent {
  char d_name[256];
};
struct DIR {
  std::filesystem::directory_iterator next;
  std::error_code error;
  dirent entry;
};
inline DIR *opendir(const char *path) {
  std::error_code error;
  std::filesystem::directory_iterator first(path, error);
  if (error) { errno = EIO; return nullptr; }
  return new DIR{std::move(first), {}, {}};
}
inline dirent *readdir(DIR *dir) {
  if (SimSd::failDirectoryRead || dir->error) { errno = EIO; return nullptr; }
  if (dir->next == std::filesystem::directory_iterator{}) return nullptr;
  std::string name = dir->next->path().filename().string();
  std::snprintf(dir->entry.d_name, sizeof(dir->entry.d_name), "%s", name.c_str());
  dir->next.increment(dir->error);
  // Library calls may use errno internally even when this entry was read.
  errno = 0;
  return &dir->entry;
}
inline int closedir(DIR *dir) {
  delete dir;
  return 0;
}
