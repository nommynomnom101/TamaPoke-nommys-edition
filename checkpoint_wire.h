#pragma once
#include <stddef.h>
#include <stdint.h>

enum class CheckpointStatus : uint8_t {
  NotChecked, Ok, Missing, Corrupt, InvalidSize, Oversize, UnsupportedVersion,
  AmbiguousGeneration, NvsReadError, InvalidSnapshot, NvsWriteError,
  NvsCommitError, VerifyFailed, Unverified, WriteSuspended,
};

struct CheckpointSlotInfo {
  CheckpointStatus status = CheckpointStatus::NotChecked;
  uint32_t generation = 0;
  int32_t nvsError = 0;
  uint32_t checksum = 0;
};

struct CheckpointResult {
  CheckpointStatus status = CheckpointStatus::NotChecked;
  CheckpointSlotInfo slots[2];
  int8_t slot = -1;
  uint32_t generation = 0;
  int32_t nvsError = 0;
};

// Internal NVS framing shared by the Pokémon, player and authority records.
namespace CheckpointWire {
constexpr size_t HEADER = 20;
constexpr size_t MAX_BYTES = 550;
struct Format {
  const char *magic;
  const char *keys[2];
  size_t readLimit;
  CheckpointStatus (*validate)(uint16_t version, const uint8_t *, size_t);
  uint16_t writeVersion = 1;
};

void seal(const Format &format, uint8_t *bytes, size_t length, uint32_t generation);
CheckpointSlotInfo read(const Format &format, int slot, uint8_t *bytes);
CheckpointResult scan(const Format &format, int unverifiedSlot = -1,
                      uint8_t *selectedBytes = nullptr);

class Writer {
public:
  Writer() = default;
  Writer(const Writer &) = delete;
  Writer &operator=(const Writer &) = delete;

  // The caller chooses a safe slot and serializes all namespace writers.
  CheckpointResult put(const Format &format, int slot, const uint8_t *bytes, size_t length);
  bool suspended() const { return unverifiedSlot >= 0; }
  int unverified() const { return unverifiedSlot; }

private:
  int8_t unverifiedSlot = -1;
  int32_t writeError = 0;
};

extern const Format pokemon;
}
