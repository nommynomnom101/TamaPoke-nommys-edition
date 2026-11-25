#include "authority_config.h"
#include "ownership.h"

#if TAMAPOKE_AUTHORITY_RECOVERY
#include "pet.h"
#include "pokemon_record_wire.h"
#include "sdmon.h"
#include "transfer.h"
#include <Preferences.h>

using namespace PokemonRecordWire;
using Status = SaveAuthorityStatus;
using Check = CheckpointStatus;

struct OwnershipTransactions::Roster {
  struct Member {
    uint64_t id = 0;
    uint32_t crc = 0;
  };
  uint32_t generation = 0;
  bool present = false;
  SdCollection::Inventory card;
  uint64_t legacy = 0;
  uint32_t activeGeneration = 0;
  Member members[PARTY_SLOTS];
};

namespace {
enum class Location : uint8_t { None, Active, Party, Collection };

bool slotValid(uint8_t slot) { return slot < PARTY_SLOTS; }
bool stored(Location location) { return location == Location::Party || location == Location::Collection; }

struct Move {
  Location before, after;
};

struct Route {
  Move primary, secondary;
};

Route routeFor(OwnershipOperation operation, uint8_t slot) {
  const auto storedAt = slot == OWNERSHIP_COLLECTION ? Location::Collection : Location::Party;
  const Move unused{Location::None, Location::None};
  switch (operation) {
    case OwnershipOperation::Deposit: return {{Location::Party, Location::Collection}, unused};
    case OwnershipOperation::Withdraw: return {{Location::Collection, Location::Party}, unused};
    case OwnershipOperation::Exchange: return {{Location::Party, Location::Collection},
                                                {Location::Collection, Location::Party}};
    case OwnershipOperation::BankActive:
    case OwnershipOperation::EndActive: return {{Location::Active, storedAt}, unused};
    case OwnershipOperation::Activate: return {{Location::Active, storedAt}, {storedAt, Location::Active}};
    case OwnershipOperation::Capture: return {{Location::None, storedAt}, unused};
    case OwnershipOperation::SettleCapture:
      return {{Location::None, storedAt}, {Location::Active, Location::Active}};
    case OwnershipOperation::ActivateFromEgg: return {{storedAt, Location::Active}, unused};
    case OwnershipOperation::DiscardActive: return {{Location::Active, Location::None}, unused};
    case OwnershipOperation::RemoveParty:
    case OwnershipOperation::RemoveCollection: return {{storedAt, Location::None}, unused};
  }
  return {};
}
}

struct OwnershipTransactions::Journal {
  OwnershipOperation operation{};
  uint8_t slot = OWNERSHIP_COLLECTION;
  uint8_t authoritySlot = 0;  // A = 1, B = 2
  ItemKey ball = ITEM_NONE;
  uint32_t authorityGeneration = 0, authorityCrc = 0;
  Roster before;
  LifecycleState life;
  PokemonSnapshot snapshots[2];

  Route route() const { return routeFor(operation, slot); }
  bool changesActive() const {
    const auto moves = route();
    return moves.primary.before == Location::Active || moves.primary.after == Location::Active ||
           moves.secondary.after == Location::Active;
  }
  bool captures() const {
    return operation == OwnershipOperation::Capture || operation == OwnershipOperation::SettleCapture;
  }
  uint32_t transaction() const { return before.generation + 1; }
};

namespace {
using Roster = OwnershipTransactions::Roster;
using Journal = OwnershipTransactions::Journal;
constexpr size_t HEADER = CheckpointWire::HEADER;
constexpr size_t ROSTER_PAYLOAD = OWNERSHIP_ROSTER_BYTES - HEADER;
constexpr size_t JOURNAL_LIFE = 16;
constexpr size_t JOURNAL_ROSTER = JOURNAL_LIFE + OwnershipWire::LIFECYCLE_BYTES;
constexpr size_t JOURNAL_SNAPSHOTS = JOURNAL_ROSTER + ROSTER_PAYLOAD;
static_assert(32 + 12 * PARTY_SLOTS == ROSTER_PAYLOAD &&
              HEADER + JOURNAL_SNAPSHOTS + 2 * POKEMON_SNAPSHOT_BYTES == OWNERSHIP_JOURNAL_BYTES,
              "Ownership v1 record sizes");

bool zeroBytes(const uint8_t *bytes, size_t length) {
  for (size_t i = 0; i < length; ++i) if (bytes[i]) return false;
  return true;
}

int findMember(const Roster &roster, uint64_t id) {
  if (id)
    for (uint8_t i = 0; i < PARTY_SLOTS; ++i) if (roster.members[i].id == id) return i;
  return -1;
}

void encodeRoster(const Roster &r, uint8_t *out) {
  put32(out, r.card.count);
  put64(out + 4, r.card.sum);
  put64(out + 12, r.card.parity);
  put64(out + 20, r.legacy);
  put32(out + 28, r.activeGeneration);
  for (size_t i = 0; i < PARTY_SLOTS; ++i) {
    put64(out + 32 + 12 * i, r.members[i].id);
    put32(out + 40 + 12 * i, r.members[i].crc);
  }
}

bool decodeRoster(const uint8_t *in, Roster &r) {
  r.card = {get32(in), get64(in + 4), get64(in + 12)};
  r.legacy = get64(in + 20);
  r.activeGeneration = get32(in + 28);
  if (!r.card.count && (r.card.sum || r.card.parity)) return false;
  for (int i = 0; i < PARTY_SLOTS; ++i) {
    const uint64_t id = get64(in + 32 + 12 * i);
    const uint32_t crc = get32(in + 40 + 12 * i);
    if ((!id && crc) || findMember(r, id) >= 0) return false;
    r.members[i] = {id, crc};
  }
  return true;
}

bool sameRoster(const Roster &a, const Roster &b) {
  if (a.present != b.present) return false;
  if (!a.present) return true;
  uint8_t left[ROSTER_PAYLOAD], right[ROSTER_PAYLOAD];
  encodeRoster(a, left);
  encodeRoster(b, right);
  return a.generation == b.generation && !memcmp(left, right, sizeof(left));
}

bool planRoster(const Journal &j, SdCollection::Inventory &unaffected, Roster &after) {
  const Route route = j.route();
  const Move moves[] = {route.primary, route.secondary};
  if (slotValid(j.slot)) {
    const auto &member = j.before.members[j.slot];
    if (route.primary.before != Location::Party && route.secondary.before != Location::Party && member.id)
      return false;
  }
  unaffected = j.before.card;
  after = j.before;
  after.present = true;
  after.generation = j.transaction();
  if (j.changesActive()) after.activeGeneration = j.authorityGeneration + 2;
  for (size_t i = 0; i < 2; ++i) {
    const auto &s = j.snapshots[i];
    if (!s.id) continue;
    uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
    if (snapshotEncode(s, bytes, sizeof(bytes)) != SnapshotStatus::Ok) return false;
    const int prior = findMember(j.before, s.id);
    if (moves[i].before == Location::Party) {
      if (prior != j.slot || j.before.members[j.slot].crc != get32(bytes + 12)) return false;
      after.members[j.slot] = {};
    } else if (prior >= 0) return false;
    if (stored(moves[i].before)) {
      if (!unaffected.count) return false;
      unaffected.include(bytes, sizeof(bytes), false);
      after.card.include(bytes, sizeof(bytes), false);
    }
  }
  for (size_t i = 0; i < 2; ++i) {
    uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
    const auto &s = j.snapshots[i];
    if (!stored(moves[i].after)) continue;
    if (snapshotEncode(s, bytes, sizeof(bytes)) != SnapshotStatus::Ok) return false;
    after.card.include(bytes, sizeof(bytes));
    if (moves[i].after == Location::Party) after.members[j.slot] = {s.id, get32(bytes + 12)};
  }
  return true;
}

bool decodeJournal(uint16_t version, const uint8_t *in, Journal &j) {
  j.operation = static_cast<OwnershipOperation>(in[0]);
  j.slot = in[1];
  j.authoritySlot = in[2];
  j.before.present = (in[3] & 1) != 0;
  j.ball = static_cast<ItemKey>(in[3] >> 1);
  j.authorityGeneration = get32(in + 4);
  j.authorityCrc = get32(in + 8);
  j.before.generation = get32(in + 12);
  if (j.operation < OwnershipOperation::Deposit ||
      j.operation > (version == 1 ? OwnershipOperation::EndActive : OwnershipOperation::RemoveCollection) ||
      (version == 2 && j.operation <= OwnershipOperation::EndActive) ||
      (version == 3 ? j.operation != OwnershipOperation::SettleCapture || !itemIsBall(j.ball)
                    : j.ball != ITEM_NONE) ||
      (!slotValid(j.slot) && j.slot != OWNERSHIP_COLLECTION) ||
      (j.operation <= OwnershipOperation::Exchange && !slotValid(j.slot)) ||
      (j.operation == OwnershipOperation::RemoveParty && !slotValid(j.slot)) ||
      ((j.operation == OwnershipOperation::RemoveCollection || j.operation == OwnershipOperation::DiscardActive) &&
       j.slot != OWNERSHIP_COLLECTION) ||
      j.authoritySlot < 1 || j.authoritySlot > 2 ||
      j.before.generation == UINT32_MAX || (!j.before.present && j.before.generation) ||
      !decodeRoster(in + JOURNAL_ROSTER, j.before)) return false;
  if (!j.before.present) {
    if (j.before.activeGeneration) return false;
    for (const auto &member : j.before.members) if (member.id) return false;
  }
  if (j.changesActive()) {
    if (!OwnershipWire::decodeLifecycle(in + JOURNAL_LIFE, j.life) || j.life.handover ||
        j.life.ending != Ending::None || (j.life.frozen && version != 3) ||
        j.life.kind != (j.route().primary.after == Location::Active ||
                        j.route().secondary.after == Location::Active ? ActiveKind::Pokemon : ActiveKind::Egg))
      return false;
    if (j.operation == OwnershipOperation::EndActive &&
        j.life.lastEnd != Ending::Farewell && j.life.lastEnd != Ending::Release) return false;
    if (j.operation == OwnershipOperation::DiscardActive &&
        j.life.lastEnd != Ending::Runaway &&
        (j.life.lastEnd != Ending::Release || j.life.eggEvoPenalty != EVO_PENALTY_LEVELS)) return false;
  } else if (!zeroBytes(in + JOURNAL_LIFE, OwnershipWire::LIFECYCLE_BYTES)) return false;
  const uint8_t *first = in + JOURNAL_SNAPSHOTS;
  const uint8_t *second = first + POKEMON_SNAPSHOT_BYTES;
  if (snapshotDecode(first, POKEMON_SNAPSHOT_BYTES, j.snapshots[0]) != SnapshotStatus::Ok ||
      !j.snapshots[0].care) return false;
  if (j.route().secondary.before != Location::None) {
    if (snapshotDecode(second, POKEMON_SNAPSHOT_BYTES, j.snapshots[1]) != SnapshotStatus::Ok ||
        !j.snapshots[1].care || j.snapshots[0].id == j.snapshots[1].id) return false;
  } else if (!zeroBytes(second, POKEMON_SNAPSHOT_BYTES)) return false;
  if (j.captures() && j.snapshots[0].origin != SnapshotOrigin::Caught)
    return false;
  SdCollection::Inventory unaffected;
  Roster after;
  return planRoster(j, unaffected, after);
}

void encodeJournal(const Journal &j, uint8_t *out) {
  out[0] = static_cast<uint8_t>(j.operation);
  out[1] = j.slot;
  out[2] = j.authoritySlot;
  out[3] = j.before.present | (static_cast<uint8_t>(j.ball) << 1);
  put32(out + 4, j.authorityGeneration);
  put32(out + 8, j.authorityCrc);
  put32(out + 12, j.before.generation);
  if (j.changesActive()) OwnershipWire::encodeLifecycle(j.life, out + JOURNAL_LIFE);
  encodeRoster(j.before, out + JOURNAL_ROSTER);
  for (size_t i = 0; i < 2; ++i)
    if (j.snapshots[i].id)
      snapshotEncode(j.snapshots[i], out + JOURNAL_SNAPSHOTS + i * POKEMON_SNAPSHOT_BYTES,
                     POKEMON_SNAPSHOT_BYTES);
}

Check validateRoster(uint16_t, const uint8_t *bytes, size_t length) {
  Roster roster;
  return length == ROSTER_PAYLOAD && decodeRoster(bytes, roster) ? Check::Ok : Check::Corrupt;
}

Check validateJournal(uint16_t version, const uint8_t *bytes, size_t length) {
  Journal journal;
  return length == OWNERSHIP_JOURNAL_BYTES - HEADER && decodeJournal(version, bytes, journal)
    ? Check::Ok : Check::Corrupt;
}

const CheckpointWire::Format rosterFormat{
  "TPOM", {OWNERSHIP_ROSTER_KEY, nullptr}, OWNERSHIP_ROSTER_BYTES, validateRoster
};
const CheckpointWire::Format journalFormat{
  "TPOJ", {OWNERSHIP_JOURNAL_KEY, nullptr}, OWNERSHIP_JOURNAL_BYTES, validateJournal, 3
};
const CheckpointWire::Format journalV2{
  "TPOJ", {OWNERSHIP_JOURNAL_KEY, nullptr}, OWNERSHIP_JOURNAL_BYTES, validateJournal, 2
};
const CheckpointWire::Format journalV1{
  "TPOJ", {OWNERSHIP_JOURNAL_KEY, nullptr}, OWNERSHIP_JOURNAL_BYTES, validateJournal
};

OwnershipResult storageError(CollectionStatus sd, const char *key = nullptr) {
  if (sd == COLLECTION_OK) return {Status::Committed};
  if (sd == COLLECTION_EXISTS) return {Status::OwnershipConflict, sd, key};
  if (sd == COLLECTION_UNHEALTHY) return {Status::StorageRecoveryRequired, sd, key};
  return {Status::OwnershipUnknown, sd, key};
}

OwnershipResult rosterError(Status status = Status::OwnershipConflict) {
  return {status, COLLECTION_OK, OWNERSHIP_ROSTER_KEY};
}

OwnershipResult journalError(Status status) {
  return {status, COLLECTION_OK, OWNERSHIP_JOURNAL_KEY};
}

OwnershipResult permit(const RecoveryOptions &options) {
  if (!OWNERSHIP_WRITES_ENABLED || options.scope != RecoveryScope::FullFixtureReplay || sdBackupActive)
    return journalError(Status::WriteSuspended);
  if (options.provenance != RecoveryProvenance::MatchedFixture)
    return journalError(Status::ProvenanceUnknown);
  return {Status::Committed};
}

Check readRoster(Roster &out) {
  uint8_t bytes[OWNERSHIP_ROSTER_BYTES];
  const auto info = CheckpointWire::read(rosterFormat, 0, bytes);
  if (info.status == Check::Ok) {
    out.present = true;
    out.generation = info.generation;
    if (!out.generation || !decodeRoster(bytes + HEADER, out)) return Check::Corrupt;
  }
  return info.status;
}

bool legacyManifest(const Party::SavedRoster &legacy, uint64_t &value) {
  value = 14695981039346656037ULL;
  for (size_t i = 0; i < PARTY_SLOTS; ++i) {
    const auto &id = legacy.identities[i];
    uint8_t bytes[COLLECTION_RECORD_BYTES] = {};
    if (id.id && collectionEncode({id.id, static_cast<CollectionOrigin>(id.origin), legacy.slots[i]}, bytes)
        != COLLECTION_OK) return false;
    for (uint8_t byte : bytes) value = (value ^ byte) * 1099511628211ULL;
  }
  return true;
}

bool matchesMember(const Roster::Member &member, const PokemonSnapshot &snapshot) {
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
  return member.id == snapshot.id && snapshotEncode(snapshot, bytes, sizeof(bytes)) == SnapshotStatus::Ok &&
         member.crc == get32(bytes + 12);
}

OwnershipResult existingJournal() {
  const auto state = ownershipKeyState(OWNERSHIP_JOURNAL_KEY);
  if (state == OwnershipKeyState::Absent) return {Status::Committed};
  return journalError(state == OwnershipKeyState::Present ? Status::OwnershipPending : Status::OwnershipJournalInvalid);
}

OwnershipResult legacyBarrier() {
  const auto state = inspectTransferJournals().state;
  switch (state) {
    case TransferJournalState::Transfer: return {Status::TransferPending, COLLECTION_OK, "xfer"};
    case TransferJournalState::TransferInvalid: return {Status::TransferInvalid, COLLECTION_OK, "xfer"};
    case TransferJournalState::Farewell: return {Status::FarewellPending, COLLECTION_OK, "fare"};
    case TransferJournalState::FarewellInvalid: return {Status::FarewellInvalid, COLLECTION_OK, "fare"};
    default: return {Status::Committed};
  }
}
}

OwnershipResult OwnershipTransactions::inspectRoster(Roster &roster, Party::SavedRoster &legacy) {
  const auto pending = existingJournal();
  if (!pending.committed()) return pending;
  const auto old = legacyBarrier();
  if (!old.committed()) return old;
  if (const char *key = Party::readSavedRoster(legacy)) return {Status::OwnershipUnknown, COLLECTION_OK, key};
  const auto status = readRoster(roster);
  if (status != Check::Missing && status != Check::Ok) return rosterError(Status::OwnershipUnknown);
  if (!roster.present) {
    const auto sd = collection.snapshotInventory(roster.card);
    if (sd != COLLECTION_OK) return storageError(sd);
    if (!legacyManifest(legacy, roster.legacy)) return rosterError(Status::OwnershipUnknown);
  }
  return verifyRoster(roster, legacy);
}

OwnershipResult OwnershipTransactions::verifyRoster(const Roster &roster, const Party::SavedRoster &legacy) {
  uint64_t legacyNow;
  if (!legacyManifest(legacy, legacyNow) || legacyNow != roster.legacy) return rosterError();
  SdCollection::Inventory actual;
  const auto sd = collection.snapshotInventory(actual);
  if (sd != COLLECTION_OK) return storageError(sd);
  if (!(roster.card == actual)) return rosterError();
  for (size_t i = 0; i < PARTY_SLOTS; ++i) {
    const uint64_t legacyId = legacy.identities[i].id;
    PokemonSnapshot snapshot;
    if (legacyId) {
      if (roster.members[i].id) return rosterError();
      const auto found = collection.readSnapshot(legacyId, snapshot);
      if (found != COLLECTION_NOT_FOUND) return storageError(found == COLLECTION_OK ? COLLECTION_EXISTS : found);
    }
    const auto &member = roster.members[i];
    if (!member.id) continue;
    const auto found = collection.readSnapshot(member.id, snapshot);
    if (found != COLLECTION_OK) return storageError(found, OWNERSHIP_ROSTER_KEY);
    if (!matchesMember(member, snapshot)) return rosterError();
  }
  return {Status::Committed, COLLECTION_OK, nullptr, roster.generation};
}

OwnershipResult OwnershipTransactions::inspectStorage() {
  Roster roster;
  Party::SavedRoster legacy;
  return inspectRoster(roster, legacy);
}

bool OwnershipTransactions::matchesActiveCommit(uint32_t generation) {
  Roster roster;
  return readRoster(roster) == Check::Ok && roster.activeGeneration == generation;
}

OwnerLocation OwnershipTransactions::storedLocation(const PokemonSnapshot &snapshot) {
  if (ownershipKeyState(OWNERSHIP_JOURNAL_KEY) != OwnershipKeyState::Absent) return OwnerLocation::Unknown;
  Roster roster;
  auto status = readRoster(roster);
  if (status != Check::Ok && status != Check::Missing) return OwnerLocation::Unknown;
  const int slot = findMember(roster, snapshot.id);
  if (slot < 0) return OwnerLocation::Collection;
  return matchesMember(roster.members[slot], snapshot) ? OwnerLocation::Party : OwnerLocation::Unknown;
}

OwnershipResult OwnershipTransactions::readParty(uint8_t slot, PokemonSnapshot &out) {
  if (!slotValid(slot)) return {};
  Roster roster;
  Party::SavedRoster legacy;
  const auto ready = inspectRoster(roster, legacy);
  if (!ready.committed()) return ready;
  SaveState active;
  const auto root = SaveAuthority{}.inspect({inspectSavedOwnership}, active, SaveAuthority::Inspection::Boot);
  if (root.status != Status::Committed) return {root.status, COLLECTION_OK, root.key};
  PokemonSnapshot snapshot;
  const auto &member = roster.members[slot];
  if (!member.id) return storageError(COLLECTION_NOT_FOUND);
  const auto found = collection.readSnapshot(member.id, snapshot);
  if (found != COLLECTION_OK) return storageError(found);
  if (!matchesMember(member, snapshot)) return rosterError();
  out = snapshot;
  return ready;
}

OwnershipResult OwnershipTransactions::projectParty(PartyMon (&out)[PARTY_SLOTS]) {
  Roster roster;
  Party::SavedRoster legacy;
  const auto ready = inspectRoster(roster, legacy);
  if (!ready.committed()) return ready;
  for (size_t i = 0; i < PARTY_SLOTS; ++i) {
    out[i] = legacy.slots[i];
    const auto &member = roster.members[i];
    if (!member.id) continue;
    PokemonSnapshot snapshot;
    const auto found = collection.readSnapshot(member.id, snapshot);
    if (found != COLLECTION_OK) return storageError(found, OWNERSHIP_ROSTER_KEY);
    if (!matchesMember(member, snapshot)) return rosterError();
    out[i] = checkpointBankedProfile(snapshot).mon;
  }
  return ready;
}

OwnershipResult OwnershipTransactions::listCollection(uint32_t offset, uint16_t limit, PokemonSnapshot *out,
                                                        uint16_t &count, bool &more, SnapshotOrigin origin) {
  count = 0;
  more = false;
  Roster roster;
  Party::SavedRoster legacy;
  const auto ready = inspectRoster(roster, legacy);
  if (!ready.committed()) return ready;
  SaveState active;
  const auto root = SaveAuthority{}.inspect({inspectSavedOwnership}, active, SaveAuthority::Inspection::Boot);
  if (root.status != Status::Committed) return {root.status, COLLECTION_OK, root.key};
  uint64_t excluded[PARTY_SLOTS];
  for (size_t i = 0; i < PARTY_SLOTS; ++i) excluded[i] = roster.members[i].id;
  return storageError(collection.listRecords(offset, limit, nullptr, out, count, more,
                                             static_cast<uint8_t>(origin), excluded));
}

OwnershipResult OwnershipTransactions::deposit(uint8_t slot, const RecoveryOptions &options) {
  return start(OwnershipOperation::Deposit, slot, 0, nullptr, nullptr, Ending::None, options);
}

OwnershipResult OwnershipTransactions::withdraw(uint64_t id, uint8_t slot, const RecoveryOptions &options) {
  return start(OwnershipOperation::Withdraw, slot, id, nullptr, nullptr, Ending::None, options);
}

OwnershipResult OwnershipTransactions::exchange(uint64_t id, uint8_t slot, const RecoveryOptions &options) {
  return start(OwnershipOperation::Exchange, slot, id, nullptr, nullptr, Ending::None, options);
}

OwnershipResult OwnershipTransactions::bankActive(uint8_t destination, const LifecycleState &egg,
                                                    const RecoveryOptions &options, Ending ending) {
  return start(ending == Ending::None ? OwnershipOperation::BankActive : OwnershipOperation::EndActive,
               destination, 0, &egg, nullptr, ending, options);
}

OwnershipResult OwnershipTransactions::activate(uint64_t id, uint8_t source, const RecoveryOptions &options,
                                                  bool abandonEgg) {
  return start(OwnershipOperation::Activate, source, id, nullptr, nullptr, Ending::None,
               options, nullptr, abandonEgg);
}

OwnershipResult OwnershipTransactions::storeCapture(const PokemonSnapshot &caught,
                                                      const RecoveryOptions &options) {
  return start(OwnershipOperation::Capture, OWNERSHIP_COLLECTION, 0, nullptr, &caught, Ending::None, options);
}

OwnershipResult OwnershipTransactions::settleCapture(const PokemonSnapshot &caught,
    const PokemonSnapshot &rewarded, const RecoveryOptions &options, ItemKey ball) {
  return start(OwnershipOperation::SettleCapture, OWNERSHIP_COLLECTION, 0, nullptr, &caught,
               Ending::None, options, &rewarded, false, false, ball);
}

OwnershipResult OwnershipTransactions::stageEnding(const LifecycleState &egg, Ending ceremony,
    bool earlyRetire, const RecoveryOptions &options) {
  if ((ceremony != Ending::Farewell && ceremony != Ending::Runaway && ceremony != Ending::Release) ||
      (earlyRetire && ceremony != Ending::Farewell)) return {};
  const bool discard = earlyRetire || ceremony == Ending::Runaway;
  return start(discard ? OwnershipOperation::DiscardActive : OwnershipOperation::EndActive,
               discard ? OWNERSHIP_COLLECTION : OWNERSHIP_FIRST_FREE, 0, &egg, nullptr,
               ceremony, options, nullptr, false, true);
}

OwnershipResult OwnershipTransactions::remove(uint8_t slot, uint64_t id, const RecoveryOptions &options) {
  return start(slot == OWNERSHIP_COLLECTION ? OwnershipOperation::RemoveCollection : OwnershipOperation::RemoveParty,
               slot, id, nullptr, nullptr, Ending::None, options);
}

SnapshotStatus initializeCaptureSnapshot(uint64_t id, const PartyMon &wild, PokemonSnapshot &out) {
  if (wild.level < 1 || wild.level > MAX_LEVEL || wild.shiny > 1) return SnapshotStatus::InvalidArgument;
  PokemonSnapshot caught;
  caught.id = id;
  caught.origin = SnapshotOrigin::Caught;
  caught.dex = wild.dex;
  caught.medals = wild.medals;
  caught.ivAtk = wild.ivAtk; caught.ivDef = wild.ivDef;
  caught.ivSpe = wild.ivSpe; caught.ivHp = wild.ivHp;
  caught.trAtk = wild.trAtk; caught.trDef = wild.trDef; caught.trSpe = wild.trSpe;
  caught.shiny = wild.shiny != 0;
  memcpy(caught.nick, wild.nick, sizeof(caught.nick));
  memcpy(caught.moves, wild.moves, sizeof(caught.moves));
  auto &care = caught.care.emplace();
  care.fullness = care.joy = care.energy = 80;
  care.hygiene = 100;
  care.battleExp = (wild.level - 1) * BATTLE_EXP_PER_LEVEL;
  care.lastLearnLevel = wild.level;
  const auto valid = snapshotValidate(caught);
  if (valid == SnapshotStatus::Ok) out = caught;
  return valid;
}

OwnershipResult OwnershipTransactions::start(OwnershipOperation operation, uint8_t slot, uint64_t id,
    const LifecycleState *egg, const PokemonSnapshot *caught, Ending ending, const RecoveryOptions &options,
    const PokemonSnapshot *rewarded, bool abandonEgg, bool defer, ItemKey ball) {
  const auto allowed = permit(options);
  if (!allowed.committed()) return allowed;
  if (suspended) return journalError(Status::WriteSuspended);
  if ((!slotValid(slot) && slot != OWNERSHIP_COLLECTION &&
       !(slot == OWNERSHIP_FIRST_FREE && operation == OwnershipOperation::EndActive)) ||
      (operation <= OwnershipOperation::Exchange && !slotValid(slot))) return {};
  Journal j;
  j.operation = operation;
  j.ball = ball;
  j.slot = slot;
  Party::SavedRoster legacy;
  const auto ready = inspectRoster(j.before, legacy);
  if (!ready.committed()) return ready;
  if (j.before.generation == UINT32_MAX) return rosterError(Status::WriteSuspended);
  SaveState active;
  const auto root = authority.inspect({inspectSavedOwnership}, active, SaveAuthority::Inspection::Boot);
  if (root.status != Status::Committed) return {root.status, COLLECTION_OK, root.key};
  j.authoritySlot = root.authority.slot + 1;
  j.authorityGeneration = root.authority.generation;
  j.authorityCrc = root.authority.slots[root.authority.slot].checksum;

  if (caught && (snapshotValidate(*caught) != SnapshotStatus::Ok ||
                 caught->origin != SnapshotOrigin::Caught)) return {};
  if (ball != ITEM_NONE && (!itemIsBall(ball) || !rewarded || !active.player.economy.bag[ball])) return {};
  if (caught || slot == OWNERSHIP_FIRST_FREE) {
    j.slot = OWNERSHIP_COLLECTION;
    for (uint8_t i = 0; i < PARTY_SLOTS; ++i) {
      if (legacy.slots[i].empty() && !j.before.members[i].id) { j.slot = i; break; }
    }
  }
  if (slotValid(j.slot) && !legacy.slots[j.slot].empty()) return {};
  if (active.lifecycle.ending != Ending::None && operation != OwnershipOperation::EndActive)
    return {Status::LifecyclePending};
  if (operation == OwnershipOperation::Activate && active.lifecycle.kind == ActiveKind::Egg) {
    if (!abandonEgg) return {Status::OwnershipConfirmationRequired};
    j.operation = OwnershipOperation::ActivateFromEgg;
  }
  if (j.changesActive()) {
    if (j.operation != OwnershipOperation::ActivateFromEgg &&
        (!active.pokemon || (active.lifecycle.frozen && ball == ITEM_NONE)))
      return {};
    if (j.authorityGeneration > UINT32_MAX - 2) return journalError(Status::WriteSuspended);
    if (egg) {
      const Ending expected = operation == OwnershipOperation::DiscardActive && ending == Ending::Farewell
        ? Ending::Release : ending == Ending::None ? active.lifecycle.lastEnd : ending;
      if (egg->lastEnd != expected ||
          (active.lifecycle.ending != Ending::None && active.lifecycle.ending != ending)) return {};
      j.life = *egg;
    } else if (rewarded) {
      if (rewarded->id != active.pokemon->id || rewarded->origin != active.pokemon->origin ||
          rewarded->dex != active.pokemon->dex || !rewarded->care ||
          (ball == ITEM_NONE ? rewarded->care->battleExp <= active.pokemon->care->battleExp
                             : rewarded->care->battleExp < active.pokemon->care->battleExp)) return {};
      j.life = active.lifecycle;
    } else {
      j.life.kind = ActiveKind::Pokemon;
      j.life.lastEnd = active.lifecycle.lastEnd;
      const auto epoch = options.verifiedRtcEpoch;
      const bool usable = epoch && epoch >= active.lifecycle.seenEpoch;
      j.life.seenEpoch = usable ? epoch : active.lifecycle.seenEpoch;
      j.life.anchorUncertain = !usable;
    }
  }

  const Route route = j.route();
  const Move moves[] = {route.primary, route.secondary};
  for (size_t i = 0; i < 2; ++i) {
    PokemonSnapshot &snapshot = j.snapshots[i];
    switch (moves[i].before) {
      case Location::Active: snapshot = rewarded ? *rewarded : *active.pokemon; break;
      case Location::None: if (i == 0 && caught) snapshot = *caught; break;
      case Location::Party:
      case Location::Collection: {
        const bool fromParty = moves[i].before == Location::Party;
        const uint64_t sourceId = fromParty ? j.before.members[j.slot].id : id;
        const bool checkPartyId = operation == OwnershipOperation::Activate ||
                                  (operation == OwnershipOperation::RemoveParty && id);
        if (!sourceId || (fromParty && checkPartyId && sourceId != id) ||
            (!fromParty && findMember(j.before, sourceId) >= 0)) return rosterError();
        const auto result = collection.readSnapshot(sourceId, snapshot);
        if (result != COLLECTION_OK) return storageError(result);
        if (!snapshot.care) return storageError(COLLECTION_UNSUPPORTED_VERSION);
        break;
      }
    }
    if (!snapshot.id || stored(moves[i].before)) continue;
    if (moves[i].before == Location::None && active.pokemon && active.pokemon->id == snapshot.id)
      return rosterError();
    for (const auto &legacyId : legacy.identities) if (legacyId.id == snapshot.id) return rosterError();
    PokemonSnapshot existing;
    const auto result = collection.readSnapshot(snapshot.id, existing);
    if (result != COLLECTION_NOT_FOUND) return storageError(result == COLLECTION_OK ? COLLECTION_EXISTS : result);
  }

  uint8_t bytes[OWNERSHIP_JOURNAL_BYTES] = {};
  const auto &format = j.ball != ITEM_NONE ? journalFormat
    : j.operation <= OwnershipOperation::EndActive ? journalV1 : journalV2;
  encodeJournal(j, bytes + HEADER);
  if (validateJournal(format.writeVersion, bytes + HEADER, sizeof(bytes) - HEADER) != Check::Ok) return {};
  CheckpointWire::seal(format, bytes, sizeof(bytes), j.transaction());
  CheckpointWire::Writer writer;
  if (writer.put(format, 0, bytes, sizeof(bytes)).status != Check::Ok) {
    suspended = true;
    return journalError(Status::PersistenceFailed);
  }
  if (defer) return {Status::Prepared, COLLECTION_OK, OWNERSHIP_JOURNAL_KEY, j.transaction()};
  const auto result = finish(j, options);
  suspended = !result.committed();
  return result;
}

OwnershipResult OwnershipTransactions::replay(const RecoveryOptions &options) {
  const auto allowed = permit(options);
  if (!allowed.committed()) return allowed;
  if (suspended) return journalError(Status::WriteSuspended);
  const auto old = legacyBarrier();
  if (!old.committed()) return old;
  uint8_t bytes[OWNERSHIP_JOURNAL_BYTES];
  const auto evidence = CheckpointWire::read(journalFormat, 0, bytes);
  if (evidence.status == Check::Missing) return inspectStorage();
  Journal j;
  if (evidence.status != Check::Ok || !decodeJournal(get16(bytes + 4), bytes + HEADER, j) ||
      evidence.generation != j.transaction()) return journalError(Status::OwnershipJournalInvalid);
  const auto result = finish(j, options);
  suspended = !result.committed();
  return result;
}

OwnershipResult OwnershipTransactions::finish(const Journal &j, const RecoveryOptions &options) {
  const auto allowed = permit(options);
  if (!allowed.committed()) return allowed;
  const auto old = legacyBarrier();
  if (!old.committed()) return old;

  Roster current, after;
  SdCollection::Inventory unaffected;
  if (!planRoster(j, unaffected, after)) return journalError(Status::OwnershipJournalInvalid);
  Party::SavedRoster legacy;
  if (const char *key = Party::readSavedRoster(legacy)) return {Status::OwnershipUnknown, COLLECTION_OK, key};
  uint64_t legacyNow;
  if (!legacyManifest(legacy, legacyNow) || legacyNow != j.before.legacy ||
      (slotValid(j.slot) && !legacy.slots[j.slot].empty())) return rosterError();
  const auto meta = readRoster(current);
  if (meta != Check::Ok && meta != Check::Missing) return rosterError(Status::OwnershipUnknown);
  const bool memberCommitted = sameRoster(current, after);
  if (!memberCommitted && !sameRoster(current, j.before)) return rosterError();

  const auto &first = j.snapshots[0];
  const auto &second = j.snapshots[1];
  const Route route = j.route();
  const bool captureReward = j.operation == OwnershipOperation::SettleCapture;
  const auto *nextLife = j.changesActive() ? &j.life : nullptr;
  const auto *outgoing = route.primary.before == Location::Active ? &first : nullptr;
  const auto *incoming = route.primary.after == Location::Active ? &first
    : route.secondary.after == Location::Active ? &second : nullptr;
  auto inspectAuthority = [&](bool apply, SaveState &state) {
    return authority.ownershipAuthority(j.authoritySlot, j.authorityGeneration, j.authorityCrc,
                                        outgoing, incoming, nextLife, captureReward, j.ball, apply, state);
  };
  SaveState state;
  auto root = inspectAuthority(false, state);
  if (root.status != Status::Committed && root.status != Status::Prepared)
    return {root.status, COLLECTION_OK, root.key, j.transaction()};
  const bool activeCommitted = j.changesActive() && root.status == Status::Committed &&
                               root.authority.generation == j.authorityGeneration + 2;
  if (j.changesActive() && memberCommitted && !activeCommitted) return rosterError();
  if (root.status == Status::Committed && !activeCommitted) {
    const auto ending = state.lifecycle.ending;
    if (j.operation == OwnershipOperation::DiscardActive) {
      const bool early = j.life.lastEnd == Ending::Release;
      if (ending != Ending::None &&
          (early ? ending != Ending::Farewell || !state.lifecycle.retirePending : ending != Ending::Runaway))
        return journalError(Status::InvalidTransition);
    } else if (j.operation == OwnershipOperation::EndActive) {
      if (ending != Ending::None && ending != j.life.lastEnd) return journalError(Status::InvalidTransition);
    } else if (ending != Ending::None || (nextLife && j.life.lastEnd != state.lifecycle.lastEnd)) {
      return journalError(Status::InvalidTransition);
    }
  }
  if (!j.changesActive() && state.pokemon &&
      (state.pokemon->id == first.id || state.pokemon->id == second.id)) return rosterError();

  SdCollection::Inventory actual;
  auto sd = collection.snapshotInventory(actual, first.id, second.id);
  if (sd != COLLECTION_OK) return storageError(sd, OWNERSHIP_JOURNAL_KEY);
  if (!(actual == unaffected)) return rosterError();
  const Move moves[] = {route.primary, route.secondary};
  for (size_t i = 0; i < 2; ++i) {
    const auto &snapshot = j.snapshots[i];
    if (!snapshot.id) continue;
    for (const auto &id : legacy.identities) if (id.id == snapshot.id) return rosterError();
    uint8_t files;
    sd = collection.inspectSnapshotFiles(snapshot, files);
    if (sd != COLLECTION_OK) return storageError(sd, OWNERSHIP_JOURNAL_KEY);
    // A committed destination must still be present on the paired card.
    // Before commit, the incoming ACTIVE source must still have an SD copy.
    const bool kept = (activeCommitted || memberCommitted) && stored(moves[i].after);
    const bool sourceNeeded = stored(moves[i].before) &&
      !(activeCommitted && moves[i].after == Location::Active) &&
      !(memberCommitted && moves[i].after == Location::None);
    if ((kept || sourceNeeded) && !(files & 0x0f))
      return storageError(COLLECTION_NOT_FOUND, OWNERSHIP_JOURNAL_KEY);
    if (files && moves[i].before == Location::Active && !stored(moves[i].after))
      return rosterError();
  }
  if (!j.changesActive() && state.pokemon) {
    PokemonSnapshot duplicate;
    sd = collection.readSnapshot(state.pokemon->id, duplicate);
    if (sd != COLLECTION_NOT_FOUND)
      return storageError(sd == COLLECTION_OK ? COLLECTION_EXISTS : sd, OWNERSHIP_JOURNAL_KEY);
    for (const auto &id : legacy.identities) if (id.id == state.pokemon->id) return rosterError();
  }
  for (size_t i = 0; i < 2; ++i) {
    if (!stored(moves[i].after)) continue;
    sd = collection.ensureSnapshot(j.snapshots[i]);
    if (sd != COLLECTION_OK) return storageError(sd, OWNERSHIP_JOURNAL_KEY);
  }

  // ACTIVE changes commit at TPSA. Storage-only operations commit at TPOM.
  // The verified journal masks the split state until TPOM and SD cleanup agree.
  if (j.changesActive() && !activeCommitted) {
    root = inspectAuthority(true, state);
    if (root.status != Status::Committed) return {root.status, COLLECTION_OK, root.key, j.transaction()};
    root = inspectAuthority(false, state);
    if (root.status != Status::Committed || root.authority.generation != j.authorityGeneration + 2)
      return journalError(Status::ReferenceMismatch);
  }
  if (!memberCommitted) {
    uint8_t bytes[OWNERSHIP_ROSTER_BYTES];
    encodeRoster(after, bytes + HEADER);
    CheckpointWire::seal(rosterFormat, bytes, sizeof(bytes), after.generation);
    CheckpointWire::Writer writer;
    if (writer.put(rosterFormat, 0, bytes, sizeof(bytes)).status != Check::Ok)
      return rosterError(Status::PersistenceFailed);
  }
  for (size_t i = 0; i < 2; ++i) {
    if (!stored(moves[i].before) || stored(moves[i].after)) continue;
    // The verified authority or roster authorizes removing this exact source.
    sd = collection.removeSnapshot(j.snapshots[i]);
    if (sd != COLLECTION_OK) return storageError(sd, OWNERSHIP_JOURNAL_KEY);
  }
  const auto verified = verifyRoster(after, legacy);
  if (!verified.committed()) return verified;
  Roster durable;
  if (readRoster(durable) != Check::Ok || !sameRoster(durable, after)) return rosterError();
  Preferences journal;
  if (!journal.begin(TAMAPOKE_SAVE_NAMESPACE, false) || !journal.remove(OWNERSHIP_JOURNAL_KEY) ||
      ownershipKeyState(OWNERSHIP_JOURNAL_KEY) != OwnershipKeyState::Absent)
    return journalError(Status::PersistenceFailed);
  return verified;
}
#endif
