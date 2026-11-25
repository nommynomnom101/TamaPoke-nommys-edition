#include "boot_authority.h"
#include "audio.h"
#include "i18n.h"
#include "pet.h"
#include "wild.h"

using Status = SaveAuthorityStatus;
using Check = CheckpointStatus;

bool BootStateHydration::install(Pet &active, const SaveState &state, uint32_t nowMs) {
  static_assert(sizeof(Pet::dexReg) == PLAYER_DEX_BYTES && sizeof(Pet::dexShinyReg) == PLAYER_DEX_BYTES &&
                sizeof(Pet::trainerName) == PLAYER_NAME_BYTES && GYM_REGIONS == PLAYER_GYM_REGIONS &&
                REGION_COUNT == LIFECYCLE_REGIONS, "Map checkpoint fields to runtime storage");
  static_assert(CER_NONE == static_cast<uint8_t>(Ending::None) &&
                CER_FAREWELL == static_cast<uint8_t>(Ending::Farewell) &&
                CER_RUNAWAY == static_cast<uint8_t>(Ending::Runaway) &&
                CER_RELEASE == static_cast<uint8_t>(Ending::Release), "Map ending kinds");
  if (active.prefs.opened) return false;

  Pet next;
  const auto &life = state.lifecycle;
  if (life.kind == ActiveKind::Pokemon) {
    if (!state.pokemon || next.restoreSnapshot(*state.pokemon, nowMs, life.seenEpoch) != SnapshotStatus::Ok)
      return false;
  } else {
    next.eggTarget = life.eggTarget;
    next.eggShiny = life.eggShiny;
    next.eggTaps = life.eggTaps;
    next.checkpointEggRegion = life.eggRegion;
    next.evoPen = life.eggEvoPenalty;
    next.bond = life.inheritedBond;
    next.starterPick = life.starterPick;
    next.ageMinutes = life.eggAge;
    next.lastTick = nowMs - life.eggTickMs;
    memcpy(next.eggByRegion, life.eggByRegion, sizeof(next.eggByRegion));
  }
  next.lastEnd = static_cast<uint8_t>(life.lastEnd);
  next.lastSeenEpoch = life.seenEpoch;
  next.frozen = life.frozen;

  const auto &p = state.player;
  memcpy(next.trainerName, p.trainerName, sizeof(next.trainerName));
  memcpy(next.dexReg, p.dex, sizeof(next.dexReg));
  memcpy(next.dexShinyReg, p.shinyDex, sizeof(next.dexShinyReg));
  next.avatar = p.avatar;
  next.region = p.region;
  next.badges = p.badges[0];
  next.badgesHard = p.hardBadges[0];
  memcpy(next.badgesX, p.badges + 1, sizeof(next.badgesX));
  memcpy(next.badgesHardX, p.hardBadges + 1, sizeof(next.badgesHardX));
  next.streak = p.streak;
  next.bestStreak = p.bestStreak;
  next.lastCareDay = p.lastCareDay;
  next.totalMedals = p.totalMedals;
  next.lastMilestone = p.lastMilestone;
  next.gameHi = p.gameHi;
  next.strHi = p.strHi;
  next.spdHi = p.spdHi;

  active = next;
  return true;
}

void BootStateHydration::installSettings(const PlayerState &p) {
  gLang = static_cast<Lang>(p.language);
  audioRestoreSettings(p.sound, p.volume);
  wildScheduler.restoreDeadline(p.wildDueEpoch);
}

bool BootStateHydration::capture(const Pet &pet, SaveState &state, uint32_t nowMs) {
  if (pet.ceremony != CER_NONE || pet.endedKind != CER_NONE || pet.retirePending) return false;
  auto &life = state.lifecycle;
  const uint32_t anchor = life.seenEpoch;
  const bool uncertain = life.anchorUncertain;
  life = {};
  life.seenEpoch = anchor;
  life.anchorUncertain = uncertain;
  life.lastEnd = static_cast<Ending>(pet.lastEnd);
  if (pet.isEgg()) {
    const uint32_t elapsed = nowMs - pet.lastTick;
    if (elapsed >= PET_TICK_MS || pet.ageMinutes >= 3 || pet.eggTaps >= 3) return false;
    state.pokemon.reset();
    life.eggTarget = pet.eggTarget;
    life.eggShiny = pet.eggShiny;
    life.eggTaps = pet.eggTaps;
    life.eggRegion = pet.checkpointEggRegion.value_or(pet.region);
    life.eggEvoPenalty = pet.evoPen;
    life.inheritedBond = pet.bond;
    life.starterPick = pet.starterPick;
    life.eggAge = pet.ageMinutes;
    life.eggTickMs = elapsed;
    memcpy(life.eggByRegion, pet.eggByRegion, sizeof(life.eggByRegion));
  } else {
    life.kind = ActiveKind::Pokemon;
    life.frozen = pet.frozen;
    if (pet.captureCheckpointSnapshot(nowMs, state.pokemon.emplace()) != SnapshotStatus::Ok)
      return false;
  }

  auto &p = state.player;
  memcpy(p.trainerName, pet.trainerName, sizeof(p.trainerName));
  memcpy(p.dex, pet.dexReg, sizeof(p.dex));
  memcpy(p.shinyDex, pet.dexShinyReg, sizeof(p.shinyDex));
  p.avatar = pet.avatar;
  p.region = pet.region;
  p.badges[0] = pet.badges;
  p.hardBadges[0] = pet.badgesHard;
  memcpy(p.badges + 1, pet.badgesX, sizeof(pet.badgesX));
  memcpy(p.hardBadges + 1, pet.badgesHardX, sizeof(pet.badgesHardX));
  p.streak = pet.streak;
  p.bestStreak = pet.bestStreak;
  p.lastCareDay = pet.lastCareDay;
  p.totalMedals = pet.totalMedals;
  p.lastMilestone = pet.lastMilestone;
  p.gameHi = pet.gameHi;
  p.strHi = pet.strHi;
  p.spdHi = pet.spdHi;
  return true;
}

namespace {
void inspectInventory(BootResult &result) {
  result.sd = collection.inspectBootStorage();
  Party::SavedRoster roster;
  result.partyKey = Party::readSavedRoster(roster);
  if (result.sd == COLLECTION_NOT_MOUNTED) result.inventory = BootInventory::SdUnavailable;
  else if (result.sd == COLLECTION_UNHEALTHY) result.inventory = BootInventory::SdRecovery;
  else if (result.sd != COLLECTION_OK) result.inventory = BootInventory::SdUnreadable;
  else if (result.partyKey) result.inventory = BootInventory::PartyUnverified;
  else result.inventory = BootInventory::Verified;
  if (result.inventory != BootInventory::Verified) return;

  for (size_t i = 0; i < PARTY_SLOTS; ++i) {
    const auto &id = roster.identities[i];
    if (!id.id) continue;
    uint8_t profile[COLLECTION_RECORD_BYTES];
    if (collectionEncode({id.id, static_cast<CollectionOrigin>(id.origin), roster.slots[i]}, profile) != COLLECTION_OK) {
      result.partyKey = "party";
      result.inventory = BootInventory::PartyUnverified;
      return;
    }
    PokemonSnapshot existing;
    const auto sd = collection.readSnapshot(id.id, existing);
    if (sd == COLLECTION_NOT_FOUND) continue;
    if (sd == COLLECTION_OK) {
      result.inventory = BootInventory::Duplicate;
      result.duplicate = id.id;
    } else {
      result.inventory = BootInventory::SdUnreadable;
      result.sd = sd;
    }
    return;
  }
}

bool damaged(const CheckpointResult &pair) {
  if (pair.status != Check::Ok || pair.slot < 0) return false;
  const auto peer = pair.slots[1 - pair.slot].status;
  return peer == Check::Corrupt || peer == Check::InvalidSize;
}

bool hasCheck(const SaveAuthorityResult &r, Check status) {
  return r.authority.status == status || r.player.status == status || r.pokemon.status == status;
}
}

BootResult bootWithAuthority(Pet &pet, uint32_t (*readMillis)(), uint32_t (*readRtc)()) {
  BootResult result;
  inspectInventory(result);
  SaveState state;
  const OwnershipProbe owners = result.inventory == BootInventory::Verified
    ? OwnershipProbe{inspectSavedOwnership} : OwnershipProbe{};
  const SaveAuthority authority;
  result.authority = authority.inspect(owners, state, SaveAuthority::Inspection::Boot);
  const auto status = result.authority.status;
  result.damagedPeer = damaged(result.authority.authority) || damaged(result.authority.player) ||
                       damaged(result.authority.pokemon);
  if (result.inventory != BootInventory::Verified) {
    if (result.inventory == BootInventory::SdRecovery) result.disposition = BootDisposition::RecoveryRequired;
    return result;
  }

  switch (status) {
    case Status::NewDevice: result.legacy = LegacyEligibility::NewDevice; return result;
    case Status::Legacy:
      result.legacy = !state.pokemon ? LegacyEligibility::Egg : state.pokemon->id
        ? LegacyEligibility::PokemonWithId : LegacyEligibility::PokemonNeedsId;
      return result;
    case Status::Prepared:
    case Status::OwnershipPending:
    case Status::TransferPending:
    case Status::FarewellPending:
    case Status::HandoverPending:
    case Status::HandoverStored:
      result.disposition = BootDisposition::RecoveryRequired;
      return result;
    case Status::Committed: break;
    default: return result;
  }
  if (state.lifecycle.ending != Ending::None) {
    result.ending = state.lifecycle.ending;
    result.disposition = BootDisposition::RecoveryRequired;
    return result;
  }

  const uint32_t epoch = readRtc ? readRtc() : 0;
  result.clock = !epoch ? BootClock::Unavailable : epoch < state.lifecycle.seenEpoch
    ? BootClock::BeforeAnchor : BootClock::Verified;
  // Applying this plan requires committing both its result and its anchor.
  // Preview always installs exactly the saved state and saved partial minute.
  result.offline = planOffline(state, epoch);
  result.hydrationFailed = !BootStateHydration::install(pet, state, readMillis());
  if (!result.hydrationFailed) {
    BootStateHydration::installSettings(state.player);
    result.disposition = BootDisposition::PreviewReady;
  }
  return result;
}

const char *BootResult::diagnostic() const {
  if (hydrationFailed) return "Hydration failed. Preserve save";
  if (hasCheck(authority, Check::UnsupportedVersion)) return "Newer save needs matching firmware";
  if (hasCheck(authority, Check::AmbiguousGeneration)) return "Checkpoint generations conflict";
  switch (inventory) {
    case BootInventory::SdUnavailable: return "Mount matching SD and reboot";
    case BootInventory::SdUnreadable: return "Inspect SD Collection or backup";
    case BootInventory::SdRecovery: return "Preserve SD recovery artifacts";
    case BootInventory::PartyUnverified: return "Verify Party, Box and identity keys";
    case BootInventory::Duplicate: return "Reconcile duplicate Party/SD identity";
    case BootInventory::Verified: break;
  }
  if (ending != Ending::None) return "Lifecycle ending needs recovery";
  switch (authority.status) {
    case Status::NewDevice: return "New device setup deferred";
    case Status::Legacy: return "Legacy conversion deferred";
    case Status::Committed: return damagedPeer ? "Read-only preview with damaged peer" : "Read-only preview";
    case Status::Prepared: return "Checkpoint intent needs recovery";
    case Status::TransferPending: return "TPT1 transfer needs recovery";
    case Status::OwnershipPending: return "Versioned ownership needs recovery";
    case Status::OwnershipJournalInvalid: return "Preserve invalid ownership journal";
    case Status::FarewellPending:
    case Status::HandoverPending:
    case Status::HandoverStored: return "Farewell or handover needs recovery";
    case Status::TransferInvalid:
    case Status::FarewellInvalid: return "Preserve invalid journal and storage";
    case Status::OwnershipConflict: return "Reconcile Pokémon ownership";
    case Status::OwnershipUnknown: return "Verify saved Pokémon ownership";
    case Status::LegacyInvalid: return "Legacy save incomplete";
    case Status::OrphanCheckpoints:
    case Status::ReferenceMismatch: return "Reconcile backup generations";
    default: return "Preserve unreadable checkpoint";
  }
}
