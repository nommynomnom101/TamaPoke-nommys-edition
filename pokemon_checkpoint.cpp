#include "pokemon_checkpoint.h"
#include "pokemon_record_wire.h"

namespace {
using Status = CheckpointStatus;

Status validatePokemon(uint16_t frameVersion, const uint8_t *payload, size_t length) {
  if (frameVersion != 1) return Status::UnsupportedVersion;
  if (length != POKEMON_SNAPSHOT_BYTES) return Status::InvalidSize;
  PokemonSnapshot snapshot;
  const uint16_t version = PokemonRecordWire::get16(payload + 4);
  auto decoded = snapshotDecode(payload, length, snapshot);
  if (decoded == SnapshotStatus::UnsupportedVersion && version > POKEMON_SNAPSHOT_VERSION)
    return Status::UnsupportedVersion;
  return decoded == SnapshotStatus::Ok && snapshot.care ? Status::Ok : Status::Corrupt;
}
static_assert(POKEMON_SNAPSHOT_VERSION == 2 &&
              CheckpointWire::HEADER + POKEMON_SNAPSHOT_BYTES == POKEMON_CHECKPOINT_BYTES,
              "TPNC v1 requires the fixed TPC1 v2 payload");
}

const CheckpointWire::Format CheckpointWire::pokemon = {
  "TPNC", {POKEMON_CHECKPOINT_KEY_A, POKEMON_CHECKPOINT_KEY_B},
  POKEMON_CHECKPOINT_READ_LIMIT, validatePokemon
};

CheckpointResult PokemonCheckpointStore::load(PokemonSnapshot &out) const {
  uint8_t bytes[POKEMON_CHECKPOINT_BYTES];
  auto result = CheckpointWire::scan(CheckpointWire::pokemon, writer.unverified(), bytes);
  if (result.status == Status::Ok)
    snapshotDecode(bytes + CheckpointWire::HEADER, POKEMON_SNAPSHOT_BYTES, out);
  return result;
}

CheckpointResult PokemonCheckpointStore::write(const PokemonSnapshot &snapshot) {
  const auto &format = CheckpointWire::pokemon;
  if (writer.suspended()) return writer.put(format, 0, nullptr, 0);

  uint8_t bytes[POKEMON_CHECKPOINT_BYTES];
  if (snapshotEncode(snapshot, bytes + CheckpointWire::HEADER, POKEMON_SNAPSHOT_BYTES) != SnapshotStatus::Ok) {
    CheckpointResult result;
    result.status = Status::InvalidSnapshot;
    return result;
  }
  auto result = CheckpointWire::scan(format);
  if (result.status != Status::Ok && result.status != Status::Missing) return result;
  const int target = result.status == Status::Missing ? 0 : 1 - result.slot;
  CheckpointWire::seal(format, bytes, sizeof(bytes), result.generation + 1);
  auto written = writer.put(format, target, bytes, sizeof(bytes));
  written.slots[1 - target] = result.slots[1 - target];
  return written;
}
