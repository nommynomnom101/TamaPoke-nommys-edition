#include "save_authority.h"
#include "ownership.h"
#include "legacy_save.h"
#include "pet.h"
#include "pokemon_record_wire.h"
#include "transfer.h"
#if TAMAPOKE_AUTHORITY_RECOVERY
#include "sdmon.h"
#endif

namespace {
using namespace PokemonRecordWire;
using Status = SaveAuthorityStatus;
using Check = CheckpointStatus;
using CheckpointWire::HEADER;

constexpr size_t REF_BYTES = 12;
constexpr size_t LIFE_BYTES = 36;
constexpr size_t PLAYER_REF = 8;
constexpr size_t POKEMON_REF = 20;
constexpr size_t LIFE = 32;
constexpr size_t PREVIOUS_PLAYER = 68;
constexpr size_t PREVIOUS_POKEMON = 80;
constexpr size_t REPLACED_PLAYER = 92;
constexpr size_t REPLACED_POKEMON = 104;
constexpr size_t PREVIOUS_AUTHORITY = 116;
constexpr size_t STAGED_PLAYER = 128;
static_assert(LIFE + LIFE_BYTES + HEADER == SAVE_AUTHORITY_COMMIT_BYTES &&
              STAGED_PLAYER + PLAYER_PAYLOAD_BYTES + POKEMON_SNAPSHOT_BYTES + HEADER == SAVE_AUTHORITY_INTENT_BYTES &&
              SAVE_AUTHORITY_INTENT_V3_BYTES <= CheckpointWire::MAX_BYTES &&
              LIFECYCLE_REGIONS == REGION_COUNT && PET_TICK_MS == 60000, "TPSA v1 layout");

constexpr uint8_t WRITE_PLAYER = 1;
constexpr uint8_t WRITE_POKEMON = 2;
constexpr uint8_t COMPLETE_HANDOVER = 4;
constexpr uint8_t DISCARD = 8;
constexpr uint8_t OWNERSHIP = 16;

enum class Phase : uint8_t { Commit = 1, Intent };
enum class Source : uint8_t { Existing, Fresh, Migration };

struct Ref {
  uint8_t slot = 0;  // 1 = A, 2 = B, 0 = absent
  uint32_t generation = 0, checksum = 0;

  explicit operator bool() const { return slot != 0; }
  int index() const { return slot - 1; }
  bool operator==(const Ref &other) const {
    return slot == other.slot && generation == other.generation && checksum == other.checksum;
  }
};

struct Root {
  Phase phase = Phase::Commit;
  Source source = Source::Existing;
  uint8_t flags = 0;
  size_t playerBytes = PLAYER_PAYLOAD_BYTES;
  size_t stagedPokemon() const { return STAGED_PLAYER + playerBytes; }
  Ref player, pokemon;
  LifecycleState life;
  Ref oldPlayer, oldPokemon, replacePlayer, replacePokemon, oldAuthority;
};

bool needsPokemon(const LifecycleState &life) {
  return life.kind == ActiveKind::Pokemon || life.handover;
}

bool banks(Ending end) { return end == Ending::Farewell || end == Ending::Release; }

bool validLife(const LifecycleState &life) {
  if (life.lastEnd > Ending::Release || life.ending > Ending::Release) return false;
  switch (life.kind) {
    case ActiveKind::Egg:
      if (life.frozen || life.retirePending || life.eggTarget < 1 ||
          life.eggTarget > DEX_COUNT || life.eggRegion >= LIFECYCLE_REGIONS ||
          life.eggAge >= 3 || life.eggTaps >= 3 || life.eggTickMs >= PET_TICK_MS ||
          life.inheritedBond > 100 ||
          (life.handover ? life.ending != life.lastEnd || !banks(life.ending)
                         : life.ending != Ending::None))
        return false;
      for (int16_t target : life.eggByRegion)
        if (target < 0 || target > DEX_COUNT) return false;
      return true;
    case ActiveKind::Pokemon:
      if (life.eggShiny || life.starterPick || life.eggTarget || life.eggTickMs || life.eggAge ||
          life.eggTaps || life.eggRegion || life.eggEvoPenalty || life.inheritedBond || life.handover ||
          (life.frozen && life.ending != Ending::None) ||
          (life.retirePending && life.ending != Ending::Farewell))
        return false;
      for (int16_t target : life.eggByRegion) if (target) return false;
      return true;
  }
  return false;
}

void encodeLife(const LifecycleState &life, uint8_t *bytes) {
  memset(bytes, 0, LIFE_BYTES);
  bytes[0] = static_cast<uint8_t>(life.kind);
  bytes[1] = (life.eggShiny ? 1 : 0) | (life.starterPick ? 2 : 0) |
             (life.frozen ? 4 : 0) | (life.retirePending ? 8 : 0) | (life.handover ? 16 : 0) |
             (life.anchorUncertain ? 32 : 0);
  bytes[2] = static_cast<uint8_t>(life.lastEnd);
  bytes[3] = static_cast<uint8_t>(life.ending);
  put32(bytes + 4, life.seenEpoch);
  put16(bytes + 8, life.eggTarget);
  put16(bytes + 10, life.eggTickMs);
  bytes[12] = life.eggAge;
  bytes[13] = life.eggTaps;
  bytes[14] = life.eggRegion;
  bytes[15] = life.eggEvoPenalty;
  bytes[16] = life.inheritedBond;
  for (size_t i = 0; i < LIFECYCLE_REGIONS; ++i)
    put16(bytes + 20 + 2 * i, life.eggByRegion[i]);
}

bool decodeLife(const uint8_t *bytes, LifecycleState &life) {
  if (bytes[1] & ~63 || bytes[17] || get16(bytes + 18)) return false;
  life.kind = static_cast<ActiveKind>(bytes[0]);
  life.eggShiny = bytes[1] & 1;
  life.starterPick = bytes[1] & 2;
  life.frozen = bytes[1] & 4;
  life.retirePending = bytes[1] & 8;
  life.handover = bytes[1] & 16;
  life.anchorUncertain = bytes[1] & 32;
  life.lastEnd = static_cast<Ending>(bytes[2]);
  life.ending = static_cast<Ending>(bytes[3]);
  life.seenEpoch = get32(bytes + 4);
  life.eggTarget = static_cast<int16_t>(get16(bytes + 8));
  life.eggTickMs = get16(bytes + 10);
  life.eggAge = bytes[12]; life.eggTaps = bytes[13]; life.eggRegion = bytes[14];
  life.eggEvoPenalty = bytes[15]; life.inheritedBond = bytes[16];
  for (size_t i = 0; i < LIFECYCLE_REGIONS; ++i)
    life.eggByRegion[i] = static_cast<int16_t>(get16(bytes + 20 + 2 * i));
  return validLife(life);
}

void encodeRef(const Ref &ref, uint8_t *bytes) {
  memset(bytes, 0, REF_BYTES);
  bytes[0] = ref.slot;
  put32(bytes + 4, ref.generation);
  put32(bytes + 8, ref.checksum);
}

bool decodeRef(const uint8_t *bytes, Ref &ref) {
  ref = {bytes[0], get32(bytes + 4), get32(bytes + 8)};
  return !bytes[1] && !get16(bytes + 2) && ref.slot <= 2 &&
         (ref || (!ref.generation && !ref.checksum));
}

bool decodeRoot(uint16_t version, const uint8_t *bytes, size_t size, Root &root) {
  const bool commit = version == 1 && size == SAVE_AUTHORITY_COMMIT_BYTES - HEADER;
  const size_t intentSize = version == 1 ? SAVE_AUTHORITY_INTENT_BYTES :
      version == 2 ? SAVE_AUTHORITY_INTENT_V2_BYTES : SAVE_AUTHORITY_INTENT_V3_BYTES;
  if ((version != 1 && version != 2 && version != 3) || (!commit && size != intentSize - HEADER))
    return false;
  root.playerBytes = version == 1 ? PLAYER_PAYLOAD_BYTES :
      version == 2 ? PLAYER_PAYLOAD_V2_BYTES : PLAYER_PAYLOAD_V3_BYTES;
  root.phase = static_cast<Phase>(bytes[0]);
  root.flags = bytes[1];
  root.source = static_cast<Source>(bytes[2]);
  if (bytes[3] || get32(bytes + 4) || !decodeRef(bytes + PLAYER_REF, root.player) ||
      !decodeRef(bytes + POKEMON_REF, root.pokemon) || !decodeLife(bytes + LIFE, root.life) ||
      !root.player || needsPokemon(root.life) != static_cast<bool>(root.pokemon))
    return false;
  if (commit)
    return root.phase == Phase::Commit && (!root.flags || root.flags == OWNERSHIP) &&
           root.source == Source::Existing && (!(root.flags & OWNERSHIP) || !root.life.handover);
  if (root.phase != Phase::Intent || root.source > Source::Migration || (root.flags & ~31) ||
      !decodeRef(bytes + PREVIOUS_PLAYER, root.oldPlayer) ||
      !decodeRef(bytes + PREVIOUS_POKEMON, root.oldPokemon) ||
      !decodeRef(bytes + REPLACED_PLAYER, root.replacePlayer) ||
      !decodeRef(bytes + REPLACED_POKEMON, root.replacePokemon) ||
      !decodeRef(bytes + PREVIOUS_AUTHORITY, root.oldAuthority))
    return false;
  if (root.source == Source::Existing ? !root.oldPlayer || !root.oldAuthority
                                      : root.oldPlayer || root.oldPokemon || root.oldAuthority)
    return false;
  if (root.source != Source::Existing &&
      (!(root.flags & WRITE_PLAYER) || root.life.handover ||
       (root.source == Source::Fresh && root.life.kind != ActiveKind::Egg)))
    return false;
  if ((root.flags & COMPLETE_HANDOVER) && (root.flags & DISCARD)) return false;
  if (root.flags & OWNERSHIP) {
    if (root.flags & (COMPLETE_HANDOVER | DISCARD) ||
        root.source != Source::Existing || root.life.handover ||
        ((root.flags & WRITE_PLAYER) && (!root.oldPokemon || !root.pokemon)) ||
        (!root.oldPokemon && !root.pokemon) ||
        (static_cast<bool>(root.flags & WRITE_POKEMON) != static_cast<bool>(root.pokemon) &&
         !(version >= 2 && (root.flags & WRITE_PLAYER) && root.pokemon == root.oldPokemon)))
      return false;
  } else if (static_cast<bool>(root.flags & (COMPLETE_HANDOVER | DISCARD)) !=
             (root.oldPokemon && !root.pokemon)) return false;
  if (root.life.handover && (!(root.pokemon == root.oldPokemon) || (root.flags & WRITE_POKEMON)))
    return false;
  if (!root.pokemon)
    for (size_t i = 0; i < POKEMON_SNAPSHOT_BYTES; ++i)
      if (bytes[root.stagedPokemon() + i]) return false;
  return true;
}

void encodeRoot(const Root &root, uint8_t *bytes) {
  bytes[0] = static_cast<uint8_t>(root.phase);
  bytes[1] = root.flags;
  bytes[2] = static_cast<uint8_t>(root.source);
  bytes[3] = 0;
  put32(bytes + 4, 0);
  encodeRef(root.player, bytes + PLAYER_REF);
  encodeRef(root.pokemon, bytes + POKEMON_REF);
  encodeLife(root.life, bytes + LIFE);
  if (root.phase == Phase::Intent) {
    encodeRef(root.oldPlayer, bytes + PREVIOUS_PLAYER);
    encodeRef(root.oldPokemon, bytes + PREVIOUS_POKEMON);
    encodeRef(root.replacePlayer, bytes + REPLACED_PLAYER);
    encodeRef(root.replacePokemon, bytes + REPLACED_POKEMON);
    encodeRef(root.oldAuthority, bytes + PREVIOUS_AUTHORITY);
  }
}

Check validateRoot(uint16_t frameVersion, const uint8_t *bytes, size_t size) {
  Root root;
  return decodeRoot(frameVersion, bytes, size, root) ? Check::Ok : Check::Corrupt;
}
const CheckpointWire::Format authority = {
  "TPSA", {SAVE_AUTHORITY_KEY_A, SAVE_AUTHORITY_KEY_B}, CheckpointWire::MAX_BYTES, validateRoot, 3
};

void sealRoot(uint8_t *bytes, size_t length, uint32_t generation) {
  auto wire = authority;
  wire.writeVersion = length == SAVE_AUTHORITY_INTENT_V3_BYTES ? 3 :
                      length == SAVE_AUTHORITY_INTENT_V2_BYTES ? 2 : 1;
  CheckpointWire::seal(wire, bytes, length, generation);
}

void sealMember(const CheckpointWire::Format &format, uint8_t *bytes, size_t payload, uint32_t generation) {
  if (&format == &CheckpointWire::player) CheckpointWire::sealPlayer(bytes, payload, generation);
  else CheckpointWire::seal(format, bytes, payload + HEADER, generation);
}

Ref refFor(int slot, const CheckpointSlotInfo &info) {
  if (info.status != Check::Ok) return {};
  return {static_cast<uint8_t>(slot + 1), info.generation, info.checksum};
}

void setResult(SaveAuthorityResult &r, Status status, const char *key = nullptr) {
  r.status = status;
  r.key = key;
}

bool readExact(const CheckpointWire::Format &format, const Ref &ref, uint8_t *bytes,
               CheckpointResult &result, SaveAuthorityResult &r) {
  const int slot = ref.index();
  const auto info = CheckpointWire::read(format, slot, bytes);
  result.slots[slot] = info;
  result.slot = slot;
  result.generation = info.generation;
  result.nvsError = info.nvsError;
  result.status = info.status;
  if (ref == refFor(slot, info)) return true;
  setResult(r, Status::ReferenceMismatch, format.keys[slot]);
  return false;
}

bool readPlayer(const Ref &ref, PlayerState &state, SaveAuthorityResult &r) {
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  return readExact(CheckpointWire::player, ref, bytes, r.player, r) &&
         CheckpointWire::decodePlayer(bytes + HEADER, state, get32(bytes + 8) - HEADER);
}

bool readPokemon(const Ref &ref, PokemonSnapshot &snapshot, SaveAuthorityResult &r) {
  uint8_t bytes[POKEMON_CHECKPOINT_READ_LIMIT];
  return readExact(CheckpointWire::pokemon, ref, bytes, r.pokemon, r) &&
         snapshotDecode(bytes + HEADER, POKEMON_SNAPSHOT_BYTES, snapshot) == SnapshotStatus::Ok;
}

}  // namespace

CollectionRecord checkpointBankedProfile(const PokemonSnapshot &snapshot) {
  CollectionRecord record;
  record.id = snapshot.id;
  record.origin = static_cast<CollectionOrigin>(snapshot.origin);
  PartyMon &m = record.mon;
  if (snapshot.care) {
    Pet level;
    level.ageMinutes = snapshot.care->ageMinutes;
    level.battleExp = snapshot.care->battleExp;
    m.level = level.level();
  } else {
    m.level = snapshot.legacyLevel;
  }
  m.dex = snapshot.dex;
  m.medals = snapshot.medals;
  m.ivAtk = snapshot.ivAtk; m.ivDef = snapshot.ivDef;
  m.ivSpe = snapshot.ivSpe; m.ivHp = snapshot.ivHp;
  m.trAtk = snapshot.trAtk; m.trDef = snapshot.trDef; m.trSpe = snapshot.trSpe;
  m.shiny = snapshot.shiny;
  const char *nameEnd = static_cast<const char *>(memchr(snapshot.nick, 0, sizeof(snapshot.nick)));
  if (nameEnd) memcpy(m.nick, snapshot.nick, nameEnd - snapshot.nick);
  memcpy(m.moves, snapshot.moves, sizeof(m.moves));
  return record;
}

namespace {
bool sameProfile(const CollectionRecord &a, const CollectionRecord &b) {
  uint8_t left[COLLECTION_RECORD_BYTES], right[COLLECTION_RECORD_BYTES];
  return collectionEncode(a, left) == COLLECTION_OK && collectionEncode(b, right) == COLLECTION_OK &&
         memcmp(left, right, sizeof(left)) == 0;
}

OwnerEvidence findOwner(OwnershipProbe probe, uint64_t id) {
  return probe.inspect ? probe.inspect(probe.context, id) : OwnerEvidence{};
}

bool requireOwner(OwnershipProbe owners, const PokemonSnapshot *snapshot, bool wantStored,
                  SaveAuthorityResult &r) {
  const uint64_t id = snapshot ? snapshot->id : 0;
  auto evidence = findOwner(owners, id);
  r.identity = id;
  r.owner = evidence.location;
  if (evidence.location == OwnerLocation::Unknown) {
    setResult(r, Status::OwnershipUnknown);
    return false;
  }
  const bool valid = wantStored
    ? (evidence.location == OwnerLocation::Party || evidence.location == OwnerLocation::Collection) &&
      sameProfile(evidence.record, checkpointBankedProfile(*snapshot))
    : evidence.location == OwnerLocation::Absent;
  if (!valid) setResult(r, Status::OwnershipConflict);
  return valid;
}

bool inspectHandover(const PokemonSnapshot &snapshot, OwnershipProbe owners, SaveAuthorityResult &r) {
  auto evidence = findOwner(owners, snapshot.id);
  r.identity = snapshot.id;
  r.owner = evidence.location;
  if (evidence.location == OwnerLocation::Absent) setResult(r, Status::HandoverPending);
  else if (evidence.location == OwnerLocation::Unknown) setResult(r, Status::OwnershipUnknown);
  else if ((evidence.location == OwnerLocation::Party || evidence.location == OwnerLocation::Collection) &&
           sameProfile(evidence.record, checkpointBankedProfile(snapshot)))
    setResult(r, Status::HandoverStored);
  else setResult(r, Status::OwnershipConflict);
  return r.status == Status::HandoverPending || r.status == Status::HandoverStored;
}

bool checkCommitted(const SaveState &state, const TransferJournalEvidence &journals,
                    OwnershipProbe owners, SaveAuthorityResult &r) {
  if (journals.state == TransferJournalState::Farewell &&
      (!state.lifecycle.handover || !sameProfile(journals.record, checkpointBankedProfile(*state.pokemon)))) {
    r.identity = journals.record.id;
    r.owner = findOwner(owners, r.identity).location;
    setResult(r, Status::FarewellPending, "fare");
    return false;
  }
  if (state.lifecycle.handover) return inspectHandover(*state.pokemon, owners, r);
  if (state.pokemon && !requireOwner(owners, &*state.pokemon, false, r)) return false;
  setResult(r, Status::Committed);
  return true;
}

bool encodeState(const SaveState &state, uint8_t *player, size_t playerSize, uint8_t *pokemon) {
  if (!validLife(state.lifecycle) || needsPokemon(state.lifecycle) != state.pokemon.has_value() ||
      !CheckpointWire::encodePlayer(state.player, player, playerSize))
    return false;
  memset(pokemon, 0, POKEMON_SNAPSHOT_BYTES);
  return !state.pokemon ||
         snapshotEncode(*state.pokemon, pokemon, POKEMON_SNAPSHOT_BYTES) == SnapshotStatus::Ok;
}

bool checkInitialSource(const Root &root, const uint8_t *payload, SaveAuthorityResult &r) {
  if (root.source == Source::Existing) return true;
  SaveState legacy;
  // Earlier detached migration intents predate the anchor uncertainty flag
  // and the legacy loader's training clamp in the checkpoint projection.
  const auto projection = root.source == Source::Migration && !root.life.anchorUncertain
    ? LegacyProjection::BeforeRecovery : LegacyProjection::Current;
  auto status = readLegacySave(legacy, r.key, nullptr, projection);
  if (root.source == Source::Fresh && status == Status::NewDevice) return true;
  if (root.source == Source::Migration && status == Status::Legacy) {
    PokemonSnapshot staged;
    if (legacy.pokemon && !legacy.pokemon->id &&
        snapshotDecode(payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES, staged) == SnapshotStatus::Ok)
      legacy.pokemon->id = staged.id;
    uint8_t player[PLAYER_PAYLOAD_V3_BYTES], pokemon[POKEMON_SNAPSHOT_BYTES], life[LIFE_BYTES];
    encodeLife(legacy.lifecycle, life);
    if (encodeState(legacy, player, root.playerBytes, pokemon) &&
        !memcmp(player, payload + STAGED_PLAYER, root.playerBytes) &&
        !memcmp(pokemon, payload + root.stagedPokemon(), sizeof(pokemon)) &&
        !memcmp(life, payload + LIFE, sizeof(life)))
      return true;
  }
  r.status = status == Status::LegacyInvalid ? status : Status::LegacyChanged;
  return false;
}

bool checkPlannedSlot(const CheckpointWire::Format &format, const Ref &before, const Ref &after,
                      const Ref &replace, bool changed, const uint8_t *payload, size_t length,
                      bool bootstrap, bool repairUnchanged, CheckpointResult &result,
                      SaveAuthorityResult &r) {
  uint8_t actual[CheckpointWire::MAX_BYTES];
  if (before && !readExact(format, before, actual, result, r)) {
    const bool damaged = result.status == Check::Missing || result.status == Check::Corrupt ||
                         result.status == Check::InvalidSize;
    if (!repairUnchanged || changed || !(after == before) || !damaged) return false;
    // The unchanged payload must also validate against this exact reference.
  }
  if (!changed && !replace && (!after || after == before)) return true;
  if (!changed || !after || (before && (before.slot == after.slot ||
      after.generation != static_cast<uint32_t>(before.generation + 1))) ||
      (replace && replace.slot != after.slot) || (bootstrap && (replace || after.slot != 1 ||
       after.generation != 1))) {
    setResult(r, Status::InvalidTransition);
    return false;
  }

  uint8_t wanted[PLAYER_CHECKPOINT_V3_BYTES];
  memcpy(wanted + HEADER, payload, length);
  sealMember(format, wanted, length, after.generation);
  if (get32(wanted + 12) != after.checksum) {
    setResult(r, Status::ReferenceMismatch, format.keys[after.index()]);
    return false;
  }
  if (bootstrap) {
    const auto peer = CheckpointWire::read(format, 1 - after.index(), actual);
    if (peer.status != Check::Missing) {
      result.slots[1 - after.index()] = peer;
      setResult(r, Status::OrphanCheckpoints, format.keys[1 - after.index()]);
      return false;
    }
  }
  const auto found = CheckpointWire::read(format, after.index(), actual);
  result.slots[after.index()] = found;
  if (found.status == Check::Missing || found.status == Check::Corrupt || found.status == Check::InvalidSize)
    return true;  // Only the planned inactive target can be repaired.
  const Ref present = refFor(after.index(), found);
  if (present && (present == replace || (present == after && !memcmp(wanted, actual, length + HEADER))))
    return true;
  setResult(r, Status::ReferenceMismatch, format.keys[after.index()]);
  return false;
}

bool checkPlan(const Root &root, const uint8_t *payload, OwnershipProbe owners,
               const TransferJournalEvidence &journals, SaveAuthorityResult &r,
               bool repairUnchanged = false, bool ownership = false) {
  if (static_cast<bool>(root.flags & OWNERSHIP) != ownership) {
    setResult(r, Status::OwnershipPending, OWNERSHIP_JOURNAL_KEY);
    return false;
  }
  PlayerState plannedPlayer;
  if (!CheckpointWire::decodePlayer(payload + STAGED_PLAYER, plannedPlayer, root.playerBytes) ||
      CheckpointWire::playerPayloadSize(plannedPlayer) != root.playerBytes) {
    setResult(r, Status::CheckpointError);
    return false;
  }
  PokemonSnapshot snapshot;
  if (root.pokemon &&
      (snapshotDecode(payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES, snapshot) != SnapshotStatus::Ok ||
       !snapshot.care)) {
    setResult(r, Status::CheckpointError);
    return false;
  }
  if (journals.state == TransferJournalState::Farewell &&
      (!root.life.handover || !sameProfile(journals.record, checkpointBankedProfile(snapshot)))) {
    r.identity = journals.record.id;
    r.owner = findOwner(owners, r.identity).location;
    setResult(r, Status::FarewellPending, "fare");
    return false;
  }
  const bool bootstrap = root.source != Source::Existing;
  if (!checkInitialSource(root, payload, r) ||
      !checkPlannedSlot(CheckpointWire::player, root.oldPlayer, root.player, root.replacePlayer,
                        root.flags & WRITE_PLAYER, payload + STAGED_PLAYER, root.playerBytes,
                        bootstrap, repairUnchanged, r.player, r) ||
      !checkPlannedSlot(CheckpointWire::pokemon, root.oldPokemon, root.pokemon, root.replacePokemon,
                        root.flags & WRITE_POKEMON, payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES,
                        bootstrap, repairUnchanged, r.pokemon, r))
    return false;
  if (root.pokemon) {
    if (!(root.flags & WRITE_POKEMON)) {
      uint8_t bytes[POKEMON_CHECKPOINT_BYTES];
      memcpy(bytes + HEADER, payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES);
      CheckpointWire::seal(CheckpointWire::pokemon, bytes, sizeof(bytes), root.pokemon.generation);
      if (get32(bytes + 12) != root.pokemon.checksum) {
        setResult(r, Status::ReferenceMismatch, CheckpointWire::pokemon.keys[root.pokemon.index()]);
        return false;
      }
    }
    if (root.life.handover) {
      if (!inspectHandover(snapshot, owners, r)) return false;
    } else if (!requireOwner(owners, &snapshot, false, r)) return false;
  } else if (bootstrap) {
    const auto scan = CheckpointWire::scan(CheckpointWire::pokemon);
    if (scan.status != Check::Missing) {
      r.pokemon = scan;
      setResult(r, Status::OrphanCheckpoints);
      return false;
    }
    if (root.source == Source::Fresh && !requireOwner(owners, nullptr, false, r)) return false;
  } else if (root.flags & (COMPLETE_HANDOVER | DISCARD)) {
    PokemonSnapshot prior;
    if (!readPokemon(root.oldPokemon, prior, r) ||
        !requireOwner(owners, &prior, root.flags & COMPLETE_HANDOVER, r))
      return false;
  }
  if (!(root.flags & WRITE_PLAYER)) {
    uint8_t bytes[PLAYER_CHECKPOINT_V3_BYTES];
    memcpy(bytes + HEADER, payload + STAGED_PLAYER, root.playerBytes);
    CheckpointWire::sealPlayer(bytes, root.playerBytes, root.player.generation);
    if (get32(bytes + 12) != root.player.checksum) {
      setResult(r, Status::ReferenceMismatch, CheckpointWire::player.keys[root.player.index()]);
      return false;
    }
  }
  setResult(r, Status::Prepared);
  return true;
}

bool readRoot(uint8_t *bytes, Root &root, SaveAuthorityResult &r) {
  r.authority = CheckpointWire::scan(authority, -1, bytes);
  if (r.authority.status != Check::Ok) return false;
  return decodeRoot(get16(bytes + 4), bytes + HEADER, get32(bytes + 8) - HEADER, root);
}

bool checkIntentPredecessor(const Root &root, SaveAuthorityResult &r) {
  const int peer = 1 - r.authority.slot;
  if (root.oldAuthority && (root.oldAuthority.index() != peer ||
      static_cast<uint32_t>(root.oldAuthority.generation + 1) != r.authority.generation)) {
    setResult(r, Status::ReferenceMismatch, authority.keys[peer]);
    return false;
  }
  const auto &info = r.authority.slots[peer];
  // The commit attempt targets this slot. If that write tore, the durable
  // intent still has the material needed to complete, subject to its guards.
  if (info.status != Check::Ok || root.oldAuthority == refFor(peer, info)) return true;
  setResult(r, Status::ReferenceMismatch, authority.keys[peer]);
  return false;
}

bool transferBarrier(const TransferJournalEvidence &journals, SaveAuthorityResult &r) {
  if (journals.state == TransferJournalState::Transfer) {
    r.identity = journals.record.id;
    setResult(r, Status::TransferPending, "xfer");
  } else if (journals.state == TransferJournalState::TransferInvalid) {
    setResult(r, Status::TransferInvalid, "xfer");
  } else if (journals.state == TransferJournalState::FarewellInvalid) {
    setResult(r, Status::FarewellInvalid, "fare");
  } else return false;
  return true;
}

bool farewellBarrier(const TransferJournalEvidence &journals, OwnershipProbe owners, SaveAuthorityResult &r) {
  if (journals.state != TransferJournalState::Farewell) return false;
  r.identity = journals.record.id;
  r.owner = findOwner(owners, r.identity).location;
  setResult(r, Status::FarewellPending, "fare");
  return true;
}

bool ownershipStorageBarrier(SaveAuthorityResult &r) {
  const auto journal = ownershipKeyState(OWNERSHIP_JOURNAL_KEY);
  if (journal != OwnershipKeyState::Absent) {
    setResult(r, journal == OwnershipKeyState::Present ? Status::OwnershipPending :
      Status::OwnershipJournalInvalid, OWNERSHIP_JOURNAL_KEY);
    return true;
  }
  if (ownershipKeyState(OWNERSHIP_ROSTER_KEY) == OwnershipKeyState::Absent) return false;
#if TAMAPOKE_AUTHORITY_RECOVERY
  const auto storage = OwnershipTransactions::inspectStorage();
  if (storage.committed()) return false;
  setResult(r, storage.status, storage.key);
#else
  setResult(r, Status::OwnershipUnknown, OWNERSHIP_ROSTER_KEY);
#endif
  return true;
}

bool samePlayer(const SaveState &a, const SaveState &b) {
  uint8_t left[PLAYER_PAYLOAD_V3_BYTES], right[PLAYER_PAYLOAD_V3_BYTES];
  const size_t size = CheckpointWire::playerPayloadSize(a.player);
  return size == CheckpointWire::playerPayloadSize(b.player) &&
         CheckpointWire::encodePlayer(a.player, left, size) &&
         CheckpointWire::encodePlayer(b.player, right, size) &&
         !memcmp(left, right, size);
}

bool sameSnapshot(const PokemonSnapshot &a, const PokemonSnapshot &b) {
  uint8_t left[POKEMON_SNAPSHOT_BYTES], right[POKEMON_SNAPSHOT_BYTES];
  return snapshotEncode(a, left, sizeof(left)) == SnapshotStatus::Ok &&
         snapshotEncode(b, right, sizeof(right)) == SnapshotStatus::Ok &&
         !memcmp(left, right, sizeof(left));
}

bool verifyTransition(const SaveState &before, const SaveState &next, Status status, uint8_t &flags) {
  const auto &a = before.lifecycle;
  const auto &b = next.lifecycle;
  if (a.handover) {
    if (b.kind != ActiveKind::Egg || b.handover || status != Status::HandoverStored) return false;
    LifecycleState expected = a;
    expected.handover = false;
    expected.ending = Ending::None;
    expected.seenEpoch = b.seenEpoch;
    expected.anchorUncertain = b.anchorUncertain;
    uint8_t left[LIFE_BYTES], right[LIFE_BYTES];
    encodeLife(expected, left);
    encodeLife(b, right);
    if (memcmp(left, right, sizeof(left)) ||
        !samePlayer(before, next)) return false;
    flags |= COMPLETE_HANDOVER;
    return true;
  }

  if (a.kind == ActiveKind::Pokemon && b.kind == ActiveKind::Egg) {
    if (a.frozen || b.lastEnd == Ending::None ||
        (a.ending != Ending::None && b.lastEnd != a.ending &&
         !(a.retirePending && b.lastEnd == Ending::Release)))
      return false;
    const bool keep = banks(b.lastEnd) && !a.retirePending;
    if (b.handover != keep) return false;
    if (keep) return sameSnapshot(*before.pokemon, *next.pokemon);
    if (a.retirePending && (b.lastEnd != Ending::Release || b.eggEvoPenalty != EVO_PENALTY_LEVELS))
      return false;
    flags |= DISCARD;
    return true;
  }

  if (a.kind == ActiveKind::Egg && b.kind == ActiveKind::Pokemon) {
    if (a.starterPick || b.frozen || b.ending != Ending::None || b.lastEnd != a.lastEnd ||
        next.pokemon->origin != SnapshotOrigin::Raised || next.pokemon->dex != a.eggTarget ||
        next.pokemon->shiny != a.eggShiny || next.pokemon->care->evoPenalty != a.eggEvoPenalty)
      return false;
    const int dex = a.eggTarget - 1;
    const uint8_t bit = 1 << (dex % 8);
    return (next.player.dex[dex / 8] & bit) && (!a.eggShiny || (next.player.shinyDex[dex / 8] & bit));
  }

  if (a.kind == ActiveKind::Pokemon) {
    return !b.handover && a.frozen == b.frozen && before.pokemon->id == next.pokemon->id &&
           before.pokemon->origin == next.pokemon->origin;
  }
  if (b.handover || a.lastEnd != b.lastEnd || a.eggShiny != b.eggShiny ||
      a.eggEvoPenalty != b.eggEvoPenalty || a.inheritedBond != b.inheritedBond ||
      (!a.starterPick && b.starterPick))
    return false;
  if (a.starterPick && !b.starterPick) return true;  // Explicit starter choice.
  if (a.eggRegion == b.eggRegion) return b.eggTarget == a.eggTarget;
  const int16_t remembered = a.eggByRegion[b.eggRegion];
  return !remembered || b.eggTarget == remembered;
}

bool checkHatchIdentity(uint64_t id, SaveAuthorityResult &r) {
  uint8_t bytes[POKEMON_CHECKPOINT_READ_LIMIT];
  for (int slot = 0; slot < 2; ++slot) {
    if (CheckpointWire::read(CheckpointWire::pokemon, slot, bytes).status != Check::Ok) continue;
    PokemonSnapshot historical;
    snapshotDecode(bytes + HEADER, POKEMON_SNAPSHOT_BYTES, historical);
    if (historical.id == id) {
      r.identity = id;
      setResult(r, Status::OwnershipConflict, CheckpointWire::pokemon.keys[slot]);
      return false;
    }
  }
  return true;
}

bool planSlot(const CheckpointWire::Format &format, const Ref &before, bool changed,
              const uint8_t *payload, size_t length, Ref &planned, Ref &replace,
              CheckpointResult &result, SaveAuthorityResult &r) {
  if (!changed) return true;
  result = CheckpointWire::scan(format);
  const bool found = result.status == Check::Ok;
  const Ref newest = found ? refFor(result.slot, result.slots[result.slot]) : Ref{};
  if ((!found && result.status != Check::Missing) || (before && !(before == newest))) {
    setResult(r, Status::CheckpointError, found ? format.keys[result.slot] : nullptr);
    return false;
  }
  const int target = found ? 1 - result.slot : 0;
  uint8_t bytes[PLAYER_CHECKPOINT_V3_BYTES];
  memcpy(bytes + HEADER, payload, length);
  sealMember(format, bytes, length, result.generation + 1);
  planned = {static_cast<uint8_t>(target + 1), result.generation + 1, get32(bytes + 12)};
  replace = refFor(target, result.slots[target]);
  return true;
}

bool writeChecked(CheckpointWire::Writer &writer, const CheckpointWire::Format &format,
                  int slot, const uint8_t *bytes, size_t size, CheckpointResult &result,
                  SaveAuthorityResult &r) {
  auto written = writer.put(format, slot, bytes, size);
  written.slots[1 - slot] = result.slots[1 - slot];
  result = written;
  if (written.status == Check::Ok) return true;
  setResult(r, Status::PersistenceFailed, format.keys[slot]);
  return false;
}

bool applySlot(CheckpointWire::Writer &writer, const CheckpointWire::Format &format,
               const Ref &ref, const Ref &replace, const uint8_t *payload, size_t size,
               CheckpointResult &result, SaveAuthorityResult &r) {
  uint8_t expected[PLAYER_CHECKPOINT_V3_BYTES], actual[CheckpointWire::MAX_BYTES];
  memcpy(expected + HEADER, payload, size);
  sealMember(format, expected, size, ref.generation);
  size += HEADER;
  const auto current = CheckpointWire::read(format, ref.index(), actual);
  const Ref present = refFor(ref.index(), current);
  if (ref == present && !memcmp(expected, actual, size)) return true;
  if ((current.status != Check::Missing && current.status != Check::Corrupt &&
       current.status != Check::InvalidSize && (!present || !(present == replace))) ||
      ref.checksum != get32(expected + 12)) {
    setResult(r, Status::ReferenceMismatch, format.keys[ref.index()]);
    return false;
  }
  return writeChecked(writer, format, ref.index(), expected, size, result, r);
}

bool repairable(Check status) {
  return status == Check::Ok || status == Check::Missing ||
         status == Check::Corrupt || status == Check::InvalidSize;
}

// Repair exact committed content from its immediate intent. A different
// valid frame at either referenced key is evidence of a mixed restore.
bool readCommitIntent(const Root &commit, const SaveAuthorityResult &r, uint8_t *bytes,
                      Root &intent) {
  const auto found = CheckpointWire::read(authority, 1 - r.authority.slot, bytes);
  if (found.status != Check::Ok || found.generation + 1 != r.authority.generation) return false;
  const uint8_t *payload = bytes + HEADER;
  uint8_t life[LIFE_BYTES];
  encodeLife(commit.life, life);
  return decodeRoot(get16(bytes + 4), payload, get32(bytes + 8) - HEADER, intent) &&
      intent.phase == Phase::Intent &&
      intent.player == commit.player && intent.pokemon == commit.pokemon &&
      (intent.flags & OWNERSHIP) == (commit.flags & OWNERSHIP) &&
      !memcmp(payload + LIFE, life, sizeof(life));
}

bool checkOwnershipCommit(const Root &commit, SaveAuthorityResult &r) {
  if (!(commit.flags & OWNERSHIP)) return true;
#if TAMAPOKE_AUTHORITY_RECOVERY
  if (OwnershipTransactions::matchesActiveCommit(r.authority.generation)) return true;
#endif
  setResult(r, Status::OwnershipPending, OWNERSHIP_ROSTER_KEY);
  return false;
}

bool checkBootMember(const CheckpointWire::Format &format, const Ref &expected, const Ref &prior,
                     CheckpointResult &pair, SaveAuthorityResult &r) {
  pair = CheckpointWire::scan(format);
  if (pair.status == Check::Missing && !expected) return true;
  if (pair.status != Check::Ok || (expected && !(expected == refFor(pair.slot, pair.slots[pair.slot])))) {
    setResult(r, Status::ReferenceMismatch, expected ? format.keys[expected.index()] : format.keys[0]);
    return false;
  }
  const int peer = 1 - pair.slot;
  const auto &older = pair.slots[peer];
  if (older.status == Check::Ok && (pair.generation - older.generation != 1 ||
      (prior && prior.index() == peer && !(prior == refFor(peer, older))))) {
    setResult(r, Status::ReferenceMismatch, format.keys[peer]);
    return false;
  }
  return true;
}

bool checkBootCommit(const Root &commit, SaveAuthorityResult &r) {
  const int peer = 1 - r.authority.slot;
  Ref expectedPokemon = commit.pokemon;
  Root intent;
  bool freshEgg = false;
  if (r.authority.slots[peer].status == Check::Ok) {
    uint8_t bytes[CheckpointWire::MAX_BYTES];
    if (!readCommitIntent(commit, r, bytes, intent)) {
      setResult(r, Status::ReferenceMismatch, authority.keys[peer]);
      return false;
    }
    if (!expectedPokemon) expectedPokemon = intent.oldPokemon;
    freshEgg = !expectedPokemon && intent.source != Source::Existing;
  }

  const bool playerOk = checkBootMember(CheckpointWire::player, commit.player, intent.oldPlayer, r.player, r);
  const bool pokemonOk = checkBootMember(CheckpointWire::pokemon, expectedPokemon, intent.oldPokemon, r.pokemon, r);
  if (pokemonOk && freshEgg && r.pokemon.status != Check::Missing) {
    setResult(r, Status::OrphanCheckpoints, CheckpointWire::pokemon.keys[r.pokemon.slot]);
    return false;
  }
  return playerOk && pokemonOk;
}

bool repairCommitted(CheckpointWire::Writer &writer, const Root &commit,
                     const TransferJournalEvidence &journals, OwnershipProbe owners,
                     SaveAuthorityResult &r) {
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  Root intent;
  if (!readCommitIntent(commit, r, bytes, intent)) return false;
  const uint8_t *payload = bytes + HEADER;

  SaveState planned;
  planned.lifecycle = commit.life;
  if (!CheckpointWire::decodePlayer(payload + STAGED_PLAYER, planned.player, intent.playerBytes) ||
      (commit.pokemon && (snapshotDecode(payload + intent.stagedPokemon(), POKEMON_SNAPSHOT_BYTES,
        planned.pokemon.emplace()) != SnapshotStatus::Ok || !planned.pokemon->care)))
    return false;
  uint8_t frame[PLAYER_CHECKPOINT_V3_BYTES];
  memcpy(frame + HEADER, payload + STAGED_PLAYER, intent.playerBytes);
  CheckpointWire::sealPlayer(frame, intent.playerBytes, commit.player.generation);
  if (get32(frame + 12) != commit.player.checksum) return false;
  if (commit.pokemon) {
    memcpy(frame + HEADER, payload + intent.stagedPokemon(), POKEMON_SNAPSHOT_BYTES);
    CheckpointWire::seal(CheckpointWire::pokemon, frame, POKEMON_CHECKPOINT_BYTES, commit.pokemon.generation);
    if (get32(frame + 12) != commit.pokemon.checksum) return false;
  }

  uint8_t actual[CheckpointWire::MAX_BYTES];
  const auto pl = CheckpointWire::read(CheckpointWire::player, commit.player.index(), actual);
  if (!repairable(pl.status) ||
      (pl.status == Check::Ok && !(commit.player == refFor(commit.player.index(), pl)))) return false;
  if (commit.pokemon) {
    const auto pk = CheckpointWire::read(CheckpointWire::pokemon, commit.pokemon.index(), actual);
    if (!repairable(pk.status) ||
        (pk.status == Check::Ok && !(commit.pokemon == refFor(commit.pokemon.index(), pk)))) return false;
  }
  if (!checkCommitted(planned, journals, owners, r)) return false;
  if (!applySlot(writer, CheckpointWire::player, commit.player, {},
                 payload + STAGED_PLAYER, intent.playerBytes, r.player, r)) return false;
  return !commit.pokemon || applySlot(writer, CheckpointWire::pokemon, commit.pokemon, {},
    payload + intent.stagedPokemon(), POKEMON_SNAPSHOT_BYTES, r.pokemon, r);
}

#if TAMAPOKE_AUTHORITY_RECOVERY
bool readState(const Root &root, SaveState &out, SaveAuthorityResult &r) {
  out.lifecycle = root.life;
  out.pokemon.reset();
  return readPlayer(root.player, out.player, r) &&
         (!root.pokemon || readPokemon(root.pokemon, out.pokemon.emplace(), r));
}

bool stagedState(const Root &root, const uint8_t *payload, SaveState &out) {
  out.lifecycle = root.life;
  out.pokemon.reset();
  return CheckpointWire::decodePlayer(payload + STAGED_PLAYER, out.player, root.playerBytes) &&
         (!root.pokemon || (snapshotDecode(payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES,
             out.pokemon.emplace()) == SnapshotStatus::Ok && out.pokemon->care));
}

bool checkReplayPeer(const CheckpointWire::Format &format, const Ref &selected, const Ref &prior,
                     SaveAuthorityResult &r) {
  if (!selected) return true;
  const int peer = 1 - selected.index();
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  const auto info = CheckpointWire::read(format, peer, bytes);
  if (repairable(info.status) && (info.status != Check::Ok ||
      (selected.generation - info.generation == 1 &&
       (!prior || prior.index() != peer || prior == refFor(peer, info))))) return true;
  setResult(r, Status::ReferenceMismatch, format.keys[peer]);
  return false;
}

bool checkReplayPlan(const Root &root, const uint8_t *payload, SaveAuthorityResult &r,
                     bool ownership = false) {
  if (!root.oldAuthority) {
    if (r.authority.slot == 0 && r.authority.generation == 1) return true;
    setResult(r, Status::ReferenceMismatch, authority.keys[r.authority.slot]);
    return false;
  }
  if (!checkReplayPeer(CheckpointWire::player, root.player, root.oldPlayer, r) ||
      !checkReplayPeer(CheckpointWire::pokemon, root.pokemon ? root.pokemon : root.oldPokemon,
                       root.oldPokemon, r)) return false;
  if (!root.pokemon && !root.oldPokemon &&
      !checkBootMember(CheckpointWire::pokemon, {}, {}, r.pokemon, r)) return false;

  const auto &prior = r.authority.slots[root.oldAuthority.index()];
  if (prior.status != Check::Ok) return true;  // The authority commit may have torn here.
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  CheckpointResult exact;
  Root previous;
  if (!readExact(authority, root.oldAuthority, bytes, exact, r) ||
      !decodeRoot(get16(bytes + 4), bytes + HEADER, get32(bytes + 8) - HEADER, previous) ||
      previous.phase != Phase::Commit || !(previous.player == root.oldPlayer) ||
      !(previous.pokemon == root.oldPokemon)) {
    setResult(r, Status::ReferenceMismatch, authority.keys[root.oldAuthority.index()]);
    return false;
  }
  if (ownership) return true;  // The ownership journal validates this transition.
  SaveState before, next;
  if (!stagedState(root, payload, next)) return false;
  before.lifecycle = previous.life;
  if (root.flags & WRITE_PLAYER) {
    if (!readPlayer(previous.player, before.player, r)) return false;
  } else before.player = next.player;
  if (previous.pokemon) {
    if (!(root.flags & WRITE_POKEMON) && root.pokemon == previous.pokemon) before.pokemon = next.pokemon;
    else if (!readPokemon(previous.pokemon, before.pokemon.emplace(), r)) return false;
  }
  uint8_t transition = 0;
  const auto status = before.lifecycle.handover ? Status::HandoverStored : Status::Committed;
  if (!verifyTransition(before, next, status, transition) ||
      transition != (root.flags & (COMPLETE_HANDOVER | DISCARD))) {
    setResult(r, Status::InvalidTransition);
    return false;
  }
  return true;
}

bool checkReplayRepair(const Root &commit, SaveAuthorityResult &r) {
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  Root intent;
  if (!readCommitIntent(commit, r, bytes, intent)) return false;
  if (intent.oldAuthority ? (intent.oldAuthority.index() != r.authority.slot ||
        intent.oldAuthority.generation + 2 != r.authority.generation) :
        (r.authority.slot != 1 || r.authority.generation != 2)) return false;
  if (!checkReplayPeer(CheckpointWire::player, commit.player, intent.oldPlayer, r) ||
      !checkReplayPeer(CheckpointWire::pokemon, commit.pokemon ? commit.pokemon : intent.oldPokemon,
                       intent.oldPokemon, r)) return false;
  if (!commit.pokemon) {
    if (intent.oldPokemon) {
      PokemonSnapshot retained;
      if (!readPokemon(intent.oldPokemon, retained, r)) return false;
    } else if (intent.source != Source::Existing && CheckpointWire::scan(CheckpointWire::pokemon).status != Check::Missing) {
      setResult(r, Status::OrphanCheckpoints);
      return false;
    }
  }
  return true;
}

bool replayStorage(RecoveryResult &r, CollectionStatus sd) {
  r.sd = sd;
  if (sd == COLLECTION_OK) return true;
  setResult(r.authority, sd == COLLECTION_EXISTS ? Status::OwnershipConflict :
    sd == COLLECTION_UNHEALTHY ? Status::StorageRecoveryRequired : Status::OwnershipUnknown);
  return false;
}

bool replayRoster(RecoveryResult &r) {
  Party::SavedRoster roster;
  if (const char *key = Party::readSavedRoster(roster)) {
    setResult(r.authority, Status::OwnershipUnknown, key);
    return false;
  }
  for (uint8_t i = 0; i < PARTY_SLOTS; ++i) {
    const auto &id = roster.identities[i];
    if (!id.id) continue;
    uint8_t record[COLLECTION_RECORD_BYTES];
    if (collectionEncode({id.id, static_cast<CollectionOrigin>(id.origin), roster.slots[i]}, record)
        != COLLECTION_OK) {
      setResult(r.authority, Status::OwnershipUnknown, "party");
      return false;
    }
    PokemonSnapshot stored;
    const auto read = collection.readSnapshot(id.id, stored);
    if (read == COLLECTION_NOT_FOUND) continue;
    r.authority.identity = id.id;
    r.authority.owner = read == COLLECTION_OK ? OwnerLocation::Duplicate : OwnerLocation::Unknown;
    return replayStorage(r, read == COLLECTION_OK ? COLLECTION_EXISTS : read);
  }
  return true;
}

bool verifyHandoverDestination(const PokemonSnapshot &expected, bool allowLegacyProfile,
                               bool mayBank, RecoveryResult &r) {
  auto &result = r.authority;
  result.identity = expected.id;
  PartyMon mon;
  PartyIdentity id;
  const auto inParty = Party::readSavedOwner(expected.id, mon, id);
  PokemonSnapshot stored;
  const auto sd = collection.readSnapshot(expected.id, stored);
  if (inParty == Party::SavedOwner::Unknown) {
    setResult(result, Status::OwnershipUnknown, "pmeta");
    return false;
  }
  if (inParty == Party::SavedOwner::Present) {
    result.owner = OwnerLocation::Party;
    if (sd == COLLECTION_NOT_FOUND && allowLegacyProfile &&
        sameProfile({id.id, static_cast<CollectionOrigin>(id.origin), mon}, checkpointBankedProfile(expected)))
      return replayStorage(r, collection.inspectBootStorage());
    setResult(result, Status::OwnershipConflict, "party");
    return false;
  }
  if (sd == COLLECTION_OK) {
    result.owner = OwnerLocation::Collection;
    const bool exact = stored.care ? sameSnapshot(expected, stored) :
      allowLegacyProfile && sameProfile(checkpointBankedProfile(expected), checkpointBankedProfile(stored));
    if (!exact) return replayStorage(r, COLLECTION_EXISTS);
    if (!mayBank || !stored.care) return replayStorage(r, collection.inspectBootStorage());
  } else if (sd != COLLECTION_NOT_FOUND && sd != COLLECTION_UNHEALTHY) {
    return replayStorage(r, sd);
  } else if (!mayBank) {
    if (sd == COLLECTION_UNHEALTHY) return replayStorage(r, sd);
    setResult(result, Status::HandoverPending);
    return false;
  }
  return replayStorage(r, collection.replayHandoverFile(expected));
}

bool trustedFixture(const RecoveryOptions &options, RecoveryResult &r) {
  if (options.provenance != RecoveryProvenance::MatchedFixture) {
    setResult(r.authority, Status::ProvenanceUnknown);
    return false;
  }
  return !sdBackupActive || replayStorage(r, COLLECTION_READ_ONLY);
}

void publishVerified(RecoveryResult &r, const SaveState &state, uint32_t rtc, bool checkpointAnchor = false) {
  if (r.authority.status != Status::Committed) return;
  if (state.lifecycle.ending != Ending::None) {
    setResult(r.authority, Status::LifecyclePending);
    return;
  }
  r.state = state;
  if (checkpointAnchor && rtc && state.lifecycle.seenEpoch && rtc >= state.lifecycle.seenEpoch &&
      !state.lifecycle.anchorUncertain)
    r.clock = planOffline(state, rtc);
}
#endif
}  // namespace

#if TAMAPOKE_AUTHORITY_RECOVERY
void OwnershipWire::encodeLifecycle(const LifecycleState &life, uint8_t *bytes) { encodeLife(life, bytes); }
bool OwnershipWire::decodeLifecycle(const uint8_t *bytes, LifecycleState &life) { return decodeLife(bytes, life); }
#endif

SaveAuthorityResult SaveAuthority::inspect(OwnershipProbe owners, SaveState &out,
                                           Inspection inspection) const {
  SaveAuthorityResult r;
  if (ownershipStorageBarrier(r)) return r;
  return inspectWithJournals(owners, out, inspection, inspectTransferJournals());
}

SaveAuthorityResult SaveAuthority::inspectWithJournals(OwnershipProbe owners, SaveState &out,
    Inspection inspection, const TransferJournalEvidence &journals, bool ownership) const {
  SaveAuthorityResult r;
  if (writer.suspended()) { setResult(r, Status::WriteSuspended); return r; }
  if (transferBarrier(journals, r)) return r;

  uint8_t bytes[CheckpointWire::MAX_BYTES];
  Root root;
  if (!readRoot(bytes, root, r)) {
    if (r.authority.status != Check::Missing || farewellBarrier(journals, owners, r)) return r;
    r.player = CheckpointWire::scan(CheckpointWire::player);
    r.pokemon = CheckpointWire::scan(CheckpointWire::pokemon);
    if (r.player.status != Check::Missing || r.pokemon.status != Check::Missing) {
      setResult(r, Status::OrphanCheckpoints);
      return r;
    }
    SaveState legacy;
    r.status = readLegacySave(legacy, r.key, &r.legacyIv);
    if (r.status == Status::NewDevice) requireOwner(owners, nullptr, false, r);
    if (r.status == Status::Legacy) {
      if (legacy.pokemon && legacy.pokemon->id && !requireOwner(owners, &*legacy.pokemon, false, r))
        return r;
      out = legacy;
    }
    return r;
  }

  if (root.phase == Phase::Intent) {
    if (checkIntentPredecessor(root, r)) checkPlan(root, bytes + HEADER, owners, journals, r);
    return r;
  }
  if (!ownership && !checkOwnershipCommit(root, r)) return r;
  if (inspection == Inspection::Boot && !checkBootCommit(root, r)) return r;
  SaveState state;
  state.lifecycle = root.life;
  if (!readPlayer(root.player, state.player, r) ||
      (root.pokemon && !readPokemon(root.pokemon, state.pokemon.emplace(), r)))
    return r;
  if (checkCommitted(state, journals, owners, r)) out = state;
  return r;
}

SaveAuthorityResult SaveAuthority::stageInitial(OwnershipProbe owners, const SaveState &initial) {
  SaveState ignored;
  auto current = inspect(owners, ignored);
  if (current.status != Status::NewDevice) return current;
  if (initial.lifecycle.kind != ActiveKind::Egg || initial.lifecycle.handover) {
    setResult(current, Status::InvalidTransition);
    return current;
  }
  return stage(owners, initial, current, nullptr);
}

SaveAuthorityResult SaveAuthority::stageMigration(OwnershipProbe owners, uint64_t (*candidateId)(void *),
                                                  void *context) {
  SaveState legacy;
  auto current = inspect(owners, legacy);
  if (current.status != Status::Legacy) return current;
  if (legacy.pokemon && !legacy.pokemon->id) {
    setResult(current, Status::IdentityUnavailable);
    for (int attempt = 0; candidateId && attempt < 64; ++attempt) {
      const uint64_t candidate = candidateId(context);
      if (!candidate) continue;
      const auto location = findOwner(owners, candidate).location;
      if (location == OwnerLocation::Unknown) {
        setResult(current, Status::OwnershipUnknown);
        return current;
      }
      if (location == OwnerLocation::Absent) {
        legacy.pokemon->id = candidate;
        setResult(current, Status::Legacy);
        break;
      }
    }
    if (!legacy.pokemon->id) return current;
  }
  return stage(owners, legacy, current, nullptr);
}

SaveAuthorityResult SaveAuthority::stageChange(OwnershipProbe owners, const SaveState &next) {
  SaveState before;
  auto current = inspect(owners, before);
  if (current.status != Status::Committed && current.status != Status::HandoverStored)
    return current;
  const auto journals = inspectTransferJournals();
  if (transferBarrier(journals, current) || farewellBarrier(journals, owners, current)) return current;
  if (ownershipKeyState(OWNERSHIP_ROSTER_KEY) != OwnershipKeyState::Absent &&
      (next.lifecycle.ending != Ending::None || next.lifecycle.handover ||
       (before.pokemon && !next.pokemon))) {
    setResult(current, Status::LifecyclePending, OWNERSHIP_ROSTER_KEY);
    return current;
  }
  return stage(owners, next, current, &before);
}

SaveAuthorityResult SaveAuthority::stage(OwnershipProbe owners, const SaveState &next,
                                         const SaveAuthorityResult &current, const SaveState *before,
                                         bool ownership) {
  SaveAuthorityResult r = current;
  Root root;
  uint8_t record[SAVE_AUTHORITY_INTENT_V3_BYTES];
  uint8_t *payload = record + HEADER;
  const size_t playerBytes = CheckpointWire::playerPayloadSize(next.player);
  const size_t pokemonAt = STAGED_PLAYER + playerBytes;
  if (!encodeState(next, payload + STAGED_PLAYER, playerBytes, payload + pokemonAt)) {
    setResult(r, Status::InvalidTransition);
    return r;
  }
  if (before) {
    uint8_t prior[CheckpointWire::MAX_BYTES];
    if (!readRoot(prior, root, r) || root.phase != Phase::Commit) {
      setResult(r, Status::CheckpointError);
      return r;
    }
    root.oldPlayer = root.player;
    root.oldPokemon = root.pokemon;
    root.oldAuthority = refFor(r.authority.slot, r.authority.slots[r.authority.slot]);
    root.flags = 0;
    if (ownership) root.flags = OWNERSHIP;
    else if (!verifyTransition(*before, next, current.status, root.flags)) {
      setResult(r, Status::InvalidTransition);
      return r;
    }
    if (!ownership && before->lifecycle.kind == ActiveKind::Egg && next.lifecycle.kind == ActiveKind::Pokemon &&
        !checkHatchIdentity(next.pokemon->id, r)) return r;
  } else {
    root.source = current.status == Status::Legacy ? Source::Migration : Source::Fresh;
  }
  root.phase = Phase::Intent;
  root.life = next.lifecycle;
  root.playerBytes = playerBytes;
  if (!before || !samePlayer(*before, next)) root.flags |= WRITE_PLAYER;
  if (!next.pokemon) root.pokemon = {};
  else if (!before || !before->pokemon || !sameSnapshot(*before->pokemon, *next.pokemon))
    root.flags |= WRITE_POKEMON;

  if (!planSlot(CheckpointWire::player, root.oldPlayer, root.flags & WRITE_PLAYER,
                payload + STAGED_PLAYER, root.playerBytes, root.player, root.replacePlayer, r.player, r) ||
      !planSlot(CheckpointWire::pokemon, root.oldPokemon, root.flags & WRITE_POKEMON,
                payload + pokemonAt, POKEMON_SNAPSHOT_BYTES, root.pokemon, root.replacePokemon, r.pokemon, r))
    return r;

  if (before && !root.flags) {
    uint8_t previous[LIFE_BYTES], wanted[LIFE_BYTES];
    encodeLife(before->lifecycle, previous);
    encodeLife(next.lifecycle, wanted);
    if (!memcmp(previous, wanted, sizeof(wanted))) return current;
  }
  encodeRoot(root, payload);
  if (!checkPlan(root, payload, owners, {}, r, false, ownership)) return r;
  const int slot = r.authority.slot < 0 ? 0 : 1 - r.authority.slot;
  const size_t recordSize = HEADER + pokemonAt + POKEMON_SNAPSHOT_BYTES;
  sealRoot(record, recordSize, r.authority.generation + 1);
  writeChecked(writer, authority, slot, record, recordSize, r.authority, r);
  return r;
}

SaveAuthorityResult SaveAuthority::resume(OwnershipProbe owners) {
  SaveAuthorityResult r;
  if (ownershipStorageBarrier(r)) return r;
  return resumeWithJournals(owners, inspectTransferJournals(), false);
}

SaveAuthorityResult SaveAuthority::resumeWithJournals(OwnershipProbe owners,
    const TransferJournalEvidence &journals, bool strict, bool ownership) {
  SaveAuthorityResult r;
  if (writer.suspended()) { setResult(r, Status::WriteSuspended); return r; }
  if (transferBarrier(journals, r)) return r;
  const auto inspection = strict ? Inspection::Boot : Inspection::Normal;
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  Root root;
  if (!readRoot(bytes, root, r) || root.phase != Phase::Intent) {
    SaveState verified;
    r = inspectWithJournals(owners, verified, inspection, journals);
    if (r.status != Status::ReferenceMismatch || root.phase != Phase::Commit ||
        r.authority.status != Check::Ok) return r;
#if TAMAPOKE_AUTHORITY_RECOVERY
    if (strict && !checkReplayRepair(root, r)) return r;
#endif
    if (!repairCommitted(writer, root, journals, owners, r)) return r;
    return inspectWithJournals(owners, verified, inspection, journals);
  }
  const uint8_t *payload = bytes + HEADER;
  if (!checkIntentPredecessor(root, r) ||
      !checkPlan(root, payload, owners, journals, r, strict, ownership)) return r;
#if TAMAPOKE_AUTHORITY_RECOVERY
  if (strict && !checkReplayPlan(root, payload, r, ownership)) return r;
#endif
  if ((strict || (root.flags & WRITE_PLAYER)) && !applySlot(writer, CheckpointWire::player, root.player, root.replacePlayer,
      payload + STAGED_PLAYER, root.playerBytes, r.player, r)) return r;
  if (root.pokemon && (strict || (root.flags & WRITE_POKEMON)) &&
      !applySlot(writer, CheckpointWire::pokemon, root.pokemon, root.replacePokemon,
      payload + root.stagedPokemon(), POKEMON_SNAPSHOT_BYTES, r.pokemon, r)) return r;

  // Validate the references and ownership again with both payloads durable.
  if (!checkPlan(root, payload, owners, journals, r, false, ownership)) return r;
  PlayerState player;
  PokemonSnapshot pokemon;
  if (!readPlayer(root.player, player, r) || (root.pokemon && !readPokemon(root.pokemon, pokemon, r)))
    return r;

  const int slot = 1 - r.authority.slot;
  root.phase = Phase::Commit;
  root.source = Source::Existing;
  root.flags = ownership ? OWNERSHIP : 0;
  encodeRoot(root, bytes + HEADER);
  sealRoot(bytes, SAVE_AUTHORITY_COMMIT_BYTES, r.authority.generation + 1);
  if (!writeChecked(writer, authority, slot, bytes, SAVE_AUTHORITY_COMMIT_BYTES, r.authority, r))
    return r;
  SaveState verified;
  return inspectWithJournals(owners, verified, inspection, journals, ownership);
}

#if TAMAPOKE_AUTHORITY_RECOVERY
SaveAuthorityResult SaveAuthority::ownershipAuthority(uint8_t baseSlot, uint32_t baseGeneration,
    uint32_t baseChecksum, const PokemonSnapshot *outgoing, const PokemonSnapshot *incoming,
    const LifecycleState *next, bool captureReward, ItemKey ball, bool apply, SaveState &state) {
  SaveAuthorityResult r;
  if (writer.suspended()) { setResult(r, Status::WriteSuspended); return r; }
  const Ref base{baseSlot, baseGeneration, baseChecksum};
  uint8_t bytes[CheckpointWire::MAX_BYTES];
  Root root;
  if (!readRoot(bytes, root, r)) return r;
  const auto selected = refFor(r.authority.slot, r.authority.slots[r.authority.slot]);
  const bool atBase = selected == base && root.phase == Phase::Commit;
  const bool atIntent = root.phase == Phase::Intent && r.authority.slot == 1 - base.index() &&
                        r.authority.generation == baseGeneration + 1;
  const bool atCommit = root.phase == Phase::Commit && r.authority.slot == base.index() &&
                        r.authority.generation == baseGeneration + 2;
  auto mismatch = [&]() {
    setResult(r, Status::ReferenceMismatch, OWNERSHIP_JOURNAL_KEY);
    return r;
  };
  auto applyReward = [&](const PokemonSnapshot &prior, PlayerState &player) {
    if (!incoming || incoming->care->battleExp < prior.care->battleExp ||
        (prior.medals & ~incoming->medals)) return false;
    if (ball != ITEM_NONE) {
      if (!itemIsBall(ball) || !player.economy.bag[ball]) return false;
      --player.economy.bag[ball];
      player.economy.checkpointV2 = true;
    }
    if (incoming->care->battleExp == prior.care->battleExp)
      return ball != ITEM_NONE && sameSnapshot(prior, *incoming);
    PokemonSnapshot allowed = prior;
    allowed.medals = incoming->medals;
    allowed.care->battleExp = incoming->care->battleExp;
    allowed.care->lastLearnLevel = incoming->care->lastLearnLevel;
    allowed.care->learnQCount = incoming->care->learnQCount;
    memcpy(allowed.moves, incoming->moves, sizeof(allowed.moves));
    memcpy(allowed.care->learnQueue, incoming->care->learnQueue, sizeof(allowed.care->learnQueue));
    if (!sameSnapshot(allowed, *incoming)) return false;
    for (uint16_t earned = incoming->medals & ~prior.medals; earned; earned &= earned - 1)
      ++player.totalMedals;
    return true;
  };
  if (atBase) {
    if (!checkBootCommit(root, r) || !readState(root, state, r)) return r;
    if (state.lifecycle.handover || (next && state.lifecycle.frozen && ball == ITEM_NONE)) return mismatch();
    if (next && !captureReward &&
        (!!outgoing != !!state.pokemon || (outgoing && !sameSnapshot(*outgoing, *state.pokemon))))
      return mismatch();
    SaveState planned = state;
    if (captureReward) {
      uint8_t before[LIFE_BYTES], after[LIFE_BYTES];
      encodeLife(state.lifecycle, before);
      encodeLife(*next, after);
      if (memcmp(before, after, sizeof(before)) || !state.pokemon ||
          !applyReward(*state.pokemon, planned.player)) return mismatch();
    }
    setResult(r, Status::Committed);
    if (!next || !apply) return r;
    planned.lifecycle = *next;
    if (incoming) planned.pokemon = *incoming;
    else planned.pokemon.reset();
    // The coordinator has verified every stored copy and the pending
    // ownership map. An incoming SD file is a source copy at this boundary.
    const OwnershipProbe plannedOwners{[](void *, uint64_t) -> OwnerEvidence {
      return {OwnerLocation::Absent};
    }};
    r = stage(plannedOwners, planned, r, &state, true);
    if (r.status != Status::Prepared) return r;
    return resumeWithJournals(plannedOwners, {}, true, true);
  }
  if (!next || (!atIntent && !atCommit)) return mismatch();
  Root intent = root;
  if (atCommit && !readCommitIntent(root, r, bytes, intent)) return mismatch();
  const auto *payload = bytes + HEADER;
  uint8_t actualLife[LIFE_BYTES], expectedLife[LIFE_BYTES];
  encodeLife(intent.life, actualLife);
  encodeLife(*next, expectedLife);
  SaveState planned;
  if (!(intent.flags & OWNERSHIP) || !(intent.oldAuthority == base) ||
      memcmp(actualLife, expectedLife, sizeof(actualLife)) ||
      !stagedState(intent, payload, planned) || !!planned.pokemon != !!incoming ||
      (incoming && !sameSnapshot(*incoming, *planned.pokemon))) return mismatch();
  PokemonSnapshot prior;
  if (static_cast<bool>(intent.oldPokemon) != (outgoing || captureReward)) return mismatch();
  if (intent.oldPokemon && !readPokemon(intent.oldPokemon, prior, r)) return r;
  if (outgoing && !sameSnapshot(*outgoing, prior)) return mismatch();
  if (captureReward) {
    SaveState expected = planned;
    if (!readPlayer(intent.oldPlayer, expected.player, r)) return r;
    if (!applyReward(prior, expected.player) ||
        !samePlayer(expected, planned)) return mismatch();
  } else if (!(intent.player == intent.oldPlayer)) return mismatch();

  if (atCommit) {
    if (!checkBootCommit(root, r) || !readState(root, state, r)) return r;
    if (!samePlayer(state, planned) ||
        (incoming && (!state.pokemon || !sameSnapshot(*incoming, *state.pokemon)))) return mismatch();
    setResult(r, Status::Committed);
    return r;
  }
  setResult(r, Status::Prepared);
  if (!apply) return r;
  const OwnershipProbe plannedOwners{[](void *, uint64_t) -> OwnerEvidence {
    return {OwnerLocation::Absent};
  }};
  return resumeWithJournals(plannedOwners, {}, true, true);
}

RecoveryResult SaveAuthority::convertLegacy(const RecoveryOptions &options,
    uint64_t (*candidateId)(void *), void *context) {
  RecoveryResult r;
  if (!trustedFixture(options, r) || !replayStorage(r, collection.inspectBootStorage()) || !replayRoster(r))
    return r;

  const OwnershipProbe owners{inspectSavedOwnership};
  SaveState state;
  auto &result = r.authority;
  result = inspect(owners, state, Inspection::Boot);
  if (options.scope == RecoveryScope::CheckpointsOnly && result.status == Status::Legacy &&
      state.lifecycle.ending != Ending::None) {
    setResult(result, Status::LifecyclePending);
    return r;
  }
  if (result.status == Status::Legacy) result = stageMigration(owners, candidateId, context);
  if (result.status == Status::Prepared) {
    Root root;
    uint8_t bytes[CheckpointWire::MAX_BYTES];
    if (!readRoot(bytes, root, result) || root.source != Source::Migration ||
        (options.scope == RecoveryScope::CheckpointsOnly &&
         (root.life.ending != Ending::None || root.life.handover))) {
      setResult(result, Status::InvalidTransition);
      return r;
    }
    result = resumeWithJournals(owners, inspectTransferJournals(), true);
    if (result.status == Status::Committed) result = inspect(owners, state, Inspection::Boot);
  }
  publishVerified(r, state, 0);
  return r;
}

RecoveryResult SaveAuthority::replay(const RecoveryOptions &options) {
  RecoveryResult r;
  if (!trustedFixture(options, r)) return r;
  auto &result = r.authority;
  const OwnershipProbe owners{inspectSavedOwnership};
  const bool checkpointsOnly = options.scope == RecoveryScope::CheckpointsOnly;
  if (writer.suspended()) { setResult(result, Status::WriteSuspended); return r; }
  const auto pending = ownershipKeyState(OWNERSHIP_JOURNAL_KEY);
  if (pending != OwnershipKeyState::Absent) {
    if (pending == OwnershipKeyState::Present && !checkpointsOnly && OWNERSHIP_WRITES_ENABLED) {
      OwnershipTransactions ownership(*this);
      const auto recovered = ownership.replay(options);
      r.sd = recovered.sd;
      if (!recovered.committed()) {
        setResult(result, recovered.status, recovered.key);
        return r;
      }
    } else {
      setResult(result, pending == OwnershipKeyState::Present ? Status::OwnershipPending :
        Status::OwnershipJournalInvalid, OWNERSHIP_JOURNAL_KEY);
      return r;
    }
  }
  if (ownershipStorageBarrier(result)) return r;
  if (ownershipKeyState(OWNERSHIP_ROSTER_KEY) != OwnershipKeyState::Absent &&
      inspectTransferJournals().state != TransferJournalState::Absent) {
    setResult(result, Status::OwnershipConflict, OWNERSHIP_ROSTER_KEY);
    return r;
  }

  // Each continue follows a verified durable transition. Failures return to
  // the harness, which can reboot before any retry.
  for (;;) {
    const auto journals = inspectTransferJournals();
    const auto fare = journals.state == TransferJournalState::Transfer ? inspectFarewellJournal() : journals;
    Root root;
    uint8_t bytes[CheckpointWire::MAX_BYTES];
    const bool hasRoot = readRoot(bytes, root, result);
    SaveState state;
    if (hasRoot && root.phase == Phase::Intent && (root.flags & OWNERSHIP)) {
      setResult(result, Status::OwnershipPending, OWNERSHIP_JOURNAL_KEY);
      return r;
    }
    if (hasRoot && root.phase == Phase::Commit && !checkOwnershipCommit(root, result)) return r;

    if (checkpointsOnly) {
      if (transferBarrier(journals, result) || farewellBarrier(fare, owners, result)) return r;
      if (!replayStorage(r, collection.inspectBootStorage())) return r;
      if (hasRoot && (root.life.ending != Ending::None || root.life.handover ||
                      (root.flags & (COMPLETE_HANDOVER | DISCARD)))) {
        setResult(result, Status::LifecyclePending);
        return r;
      }
    }

    if (transferBarrier(journals, result)) {
      if (journals.state != TransferJournalState::Transfer || fare.state != TransferJournalState::Absent)
        return r;
      if (hasRoot) {
        // An active intent and a TPT1 journal carry no cross-journal order.
        if (root.phase != Phase::Commit || root.life.handover || root.life.ending != Ending::None)
          return r;
        if (!checkBootCommit(root, result) || !readState(root, state, result)) return r;
      } else {
        if (result.authority.status != Check::Missing) return r;
        const auto legacy = inspectWithJournals({}, state, Inspection::Boot, {});
        // The strict transfer code checks the active ID against the partial
        // roster itself. An identity-less active creature cannot be excluded.
        if (legacy.status == Status::OrphanCheckpoints) return r;
        result.status = readLegacySave(state, result.key);
        if (result.status != Status::Legacy || (state.pokemon && !state.pokemon->id)) {
          if (result.status == Status::Legacy) setResult(result, Status::TransferPending, "xfer");
          return r;
        }
      }
      const uint64_t protectedId = state.pokemon ? state.pokemon->id : 0;
      if (protectedId && (protectedId == journals.record.id || protectedId == journals.displacedId)) {
        setResult(result, Status::OwnershipConflict, "xfer");
        return r;
      }
      const auto transfer = TransferCoordinator::replayPending(protectedId);
      if (transfer != TRANSFER_OK) {
        r.sd = collection.status();
        setResult(result, transfer == TRANSFER_RECORD_CONFLICT ? Status::OwnershipConflict :
          transfer == TRANSFER_NVS_ERROR ? Status::PersistenceFailed : Status::TransferPending, "xfer");
        return r;
      }
      continue;
    }

    const auto baseSd = checkpointsOnly ? r.sd : collection.inspectBootStorage();
    r.sd = baseSd;
    if (!hasRoot) {
      result = inspect(owners, state, Inspection::Boot);
      if (result.status != Status::Legacy && result.status != Status::OwnershipUnknown &&
          result.status != Status::NewDevice) return r;
      if (baseSd == COLLECTION_UNHEALTHY && fare.state == TransferJournalState::Absent &&
          readLegacySave(state, result.key) == Status::Legacy) {
        if (state.pokemon && !state.pokemon->id) {
          replayStorage(r, baseSd);
          return r;
        }
        if (!replayStorage(r, collection.replayLooseArtifacts(state.pokemon ? state.pokemon->id : 0))) return r;
      } else if (!replayStorage(r, baseSd)) return r;
      if (replayRoster(r)) result = inspect(owners, state, Inspection::Boot);
      return r;
    }

    Root intent;
    uint8_t intentBytes[CheckpointWire::MAX_BYTES];
    const bool committed = root.phase == Phase::Commit;
    const bool hasIntent = committed && readCommitIntent(root, result, intentBytes, intent);
    const Root &plan = committed ? intent : root;
    if (checkpointsOnly && hasIntent && (intent.flags & (COMPLETE_HANDOVER | DISCARD))) {
      setResult(result, Status::LifecyclePending);
      return r;
    }
    const bool completing = (!committed || hasIntent) && (plan.flags & COMPLETE_HANDOVER);
    const bool hasFare = fare.state == TransferJournalState::Farewell;
    std::optional<PokemonSnapshot> handover;
    SaveAuthorityResult references = result;
    const bool exact = committed && checkBootCommit(root, references) && readState(root, state, references);
    if (root.life.handover) {
      if (exact) handover = state.pokemon;
      else {
        SaveState staged;
        const uint8_t *payload = (committed ? intentBytes : bytes) + HEADER;
        if ((committed && !hasIntent) || !stagedState(committed ? intent : root, payload, staged)) {
          setResult(result, Status::ReferenceMismatch);
          return r;
        }
        handover = staged.pokemon;
      }
    } else if (completing) {
      if (!readPokemon(plan.oldPokemon, handover.emplace(), result)) return r;
    }
    if (hasFare && (!handover || !sameProfile(fare.record, checkpointBankedProfile(*handover)))) {
      farewellBarrier(fare, owners, result);
      return r;
    }

    if (exact && root.life.handover) {
      if (!replayStorage(r, collection.inspectReplayStorage(handover->id, 0, true))) return r;
    } else if (baseSd == COLLECTION_UNHEALTHY && exact && !handover) {
      if (!replayStorage(r, collection.replayLooseArtifacts(state.pokemon ? state.pokemon->id : 0))) return r;
    } else if (!replayStorage(r, baseSd)) return r;
    if (!replayRoster(r)) return r;

    if (handover) {
      if (completing || exact) {
        if (!verifyHandoverDestination(*handover, hasFare || (committed && completing),
                                       exact && root.life.handover, r)) return r;
      } else if (findOwner(owners, handover->id).location != OwnerLocation::Absent &&
                 !verifyHandoverDestination(*handover, hasFare, false, r)) return r;
    }

    // An exact fare is subordinate to the TPSA handover. Only the verified
    // completion path below can remove it, after TPSA has committed the egg.
    const TransferJournalEvidence barriers = completing ? TransferJournalEvidence{} : journals;
    if (!exact) {
      result = resumeWithJournals(owners, barriers, true);
      if (result.status != Status::Committed && result.status != Status::HandoverPending &&
          result.status != Status::HandoverStored) return r;
      continue;
    }
    result = inspectWithJournals(owners, state, Inspection::Boot, barriers);
    if (result.status == Status::HandoverStored) {
      SaveState egg = state;
      egg.pokemon.reset();
      egg.lifecycle.handover = false;
      egg.lifecycle.ending = Ending::None;
      const uint32_t now = options.verifiedRtcEpoch;
      if (now && now >= egg.lifecycle.seenEpoch) {
        egg.lifecycle.seenEpoch = now;
        egg.lifecycle.anchorUncertain = false;
      } else egg.lifecycle.anchorUncertain = true;
      result = stage(owners, egg, result, &state);
      if (result.status != Status::Prepared) return r;
      continue;
    }
    if (result.status == Status::Committed && completing && hasFare && !clearVerifiedFarewell(fare.record)) {
      setResult(result, Status::PersistenceFailed, "fare");
      return r;
    }
    publishVerified(r, state, options.verifiedRtcEpoch, hasIntent && intent.source != Source::Migration);
    return r;
  }
}
#endif
