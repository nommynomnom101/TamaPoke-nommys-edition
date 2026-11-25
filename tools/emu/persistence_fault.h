#pragma once

// An isolated test can stop execution at a completed persistent operation.
// The observer is unset during ordinary emulator and regression runs.
inline void (*afterPersistentOperation)(const char *operation, const char *key) = nullptr;

inline void observePersistence(const char *operation, const char *key) {
  if (afterPersistentOperation) afterPersistentOperation(operation, key);
}
