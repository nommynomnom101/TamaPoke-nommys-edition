#pragma once
#include "checkpoint_wire.h"
#include "pokemon_snapshot.h"

inline constexpr char POKEMON_CHECKPOINT_KEY_A[] = "pkcp_a";
inline constexpr char POKEMON_CHECKPOINT_KEY_B[] = "pkcp_b";
constexpr size_t POKEMON_CHECKPOINT_BYTES = 122;
constexpr size_t POKEMON_CHECKPOINT_READ_LIMIT = 256;

// Serialize calls with all namespace writers. An unverified write is
// quarantined and suspends further writes for this instance.
class PokemonCheckpointStore {
public:
  CheckpointResult load(PokemonSnapshot &out) const;
  CheckpointResult write(const PokemonSnapshot &snapshot);

private:
  CheckpointWire::Writer writer;
};
