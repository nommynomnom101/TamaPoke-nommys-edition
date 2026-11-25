#pragma once
#include <stddef.h>
#include <stdint.h>
#include <optional>

enum class SnapshotOrigin : uint8_t { Raised = 1, Caught = 2 };

struct PokemonCareState {
  uint32_t ageMinutes = 0;
  uint32_t battleExp = 0;
  uint32_t farewellDeclinedAge = 0;
  uint32_t bondAccountingDay = 0;  // UTC day of the daily bond counter, 0 if unset
  uint16_t activeTickMs = 0;       // active time already spent toward the next minute
  uint8_t fullness = 0, joy = 0, energy = 0, hygiene = 0, weight = 0;
  uint8_t poops = 0, bond = 0;
  bool berryKnown = false, sleeping = false;
  uint8_t sleepMode = 0;           // SLEEP_NONE, SLEEP_AUTO, SLEEP_PLAYER
  uint8_t careMistakes = 0, mistakeCooldown = 0, neglectTicks = 0;
  uint8_t goodTicks = 0, bondToday = 0;
  uint8_t evoPenalty = 0, evoDeclinedLv = 0, lastLearnLevel = 0;
  uint8_t learnQCount = 0;
  uint8_t learnQueue[8] = {};
};

struct PokemonSnapshot {
  uint64_t id = 0;
  SnapshotOrigin origin = SnapshotOrigin::Raised;
  int16_t dex = 0;
  uint16_t medals = 0;
  uint8_t ivAtk = 0, ivDef = 0, ivSpe = 0, ivHp = 0;
  uint8_t trAtk = 0, trDef = 0, trSpe = 0;
  bool shiny = false;
  char nick[12] = "";
  uint8_t moves[4] = {};

  // TPC1 v1 carries a banked level. TPC1 v2 carries exact progression and
  // derives the level from it. A missing care value also means unknown age/EXP.
  uint16_t legacyLevel = 0;
  std::optional<PokemonCareState> care;
};

enum class SnapshotStatus : uint8_t { Ok, InvalidArgument, Corrupt, UnsupportedVersion };

constexpr uint16_t POKEMON_SNAPSHOT_VERSION = 2;
constexpr size_t POKEMON_SNAPSHOT_BYTES = 102;

// Validates a complete v2 value without encoding it.
SnapshotStatus snapshotValidate(const PokemonSnapshot &snapshot);

// Writes a complete v2 record. A legacy-only snapshot cannot be encoded as v2.
// The output buffer is left alone on failure.
SnapshotStatus snapshotEncode(const PokemonSnapshot &snapshot, uint8_t *out, size_t capacity);

// Accepts TPC1 v1 and v2. The output object is left alone on failure.
SnapshotStatus snapshotDecode(const uint8_t *data, size_t length, PokemonSnapshot &out);
