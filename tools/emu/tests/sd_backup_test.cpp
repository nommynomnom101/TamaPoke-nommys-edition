#include "sd_backup_walk.h"
#include <cstdio>

int main() {
  int file = 1;
  int reads = 0, visits = 0;
  bool ok = sdBackupEachEntry([&]() -> int * {
    if (reads++ == 0) return &file;
    errno = EIO;                   // one file listed, then the card fails
    return nullptr;
  }, [&](int) { ++visits; return true; });
  if (ok || visits != 1) { puts("FAIL truncated SD inventory looked complete"); return 1; }
  puts("PASS directory I/O failure after a file rejects the inventory");

  reads = 0;
  ok = sdBackupEachEntry([&]() -> int * { return reads++ == 0 ? &file : nullptr; },
                         [](int) { errno = EIO; return true; });
  if (!ok) { puts("FAIL child operation's stale errno leaked into EOF"); return 1; }
  puts("PASS true end-of-directory does not inherit stale errno");

  reads = 0;
  ok = sdBackupEachEntry([&]() { ++reads; return &file; }, [](int) { return false; });
  if (ok || reads != 1) { puts("FAIL unreadable child did not abort inventory"); return 1; }
  puts("PASS unreadable child aborts inventory");
  return 0;
}
