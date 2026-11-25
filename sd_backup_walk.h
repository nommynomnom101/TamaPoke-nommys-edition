#pragma once
#include <errno.h>

// readdir returns null both at end-of-directory and on an I/O error. Reset
// errno immediately before each read; opening/checksumming a child may set it.
template <class ReadNext, class Visit>
bool sdBackupEachEntry(ReadNext readNext, Visit visit) {
  while (true) {
    errno = 0;
    auto *entry = readNext();
    if (!entry) return errno == 0;
    if (!visit(*entry)) return false;
  }
}
