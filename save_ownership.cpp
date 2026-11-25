#include "save_authority.h"
#include "ownership.h"

OwnerEvidence inspectSavedOwnership(void *, uint64_t id) {
  if (ownershipKeyState(OWNERSHIP_JOURNAL_KEY) != OwnershipKeyState::Absent) return {};
  PartyMon mon;
  PartyIdentity identity;
  const auto nvsOwner = Party::readSavedOwner(id, mon, identity);
  if (nvsOwner == Party::SavedOwner::Unknown || collection.status() != COLLECTION_OK) return {};
  if (!id) {
    PokemonSnapshot entry;
    uint16_t count;
    bool more;
    if (nvsOwner == Party::SavedOwner::Present) return {OwnerLocation::Party};
    if (collection.listSnapshots(0, 1, &entry, count, more) != COLLECTION_OK) return {};
    return {count ? OwnerLocation::Collection : OwnerLocation::Absent};
  }
  PokemonSnapshot entry;
  const auto sd = collection.readSnapshot(id, entry);
  if (sd != COLLECTION_OK && sd != COLLECTION_NOT_FOUND) return {};
  if (nvsOwner == Party::SavedOwner::Present) {
    if (sd == COLLECTION_OK) return {OwnerLocation::Duplicate};
    return {OwnerLocation::Party, {identity.id, static_cast<CollectionOrigin>(identity.origin), mon}};
  }
  if (sd == COLLECTION_OK) {
#if TAMAPOKE_AUTHORITY_RECOVERY
    const auto location = OwnershipTransactions::storedLocation(entry);
    return {location, checkpointBankedProfile(entry)};
#else
    return {OwnerLocation::Collection, checkpointBankedProfile(entry)};
#endif
  }
  return {OwnerLocation::Absent};
}
