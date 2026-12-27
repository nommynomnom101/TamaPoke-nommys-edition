#include "gameplay_save.h"

#if TAMAPOKE_AUTHORITY_RECOVERY
#include "audio.h"
#include "boot_authority.h"
#include "i18n.h"
#include "pet.h"
#include "sdmon.h"
#include "wild.h"
#include "device_settings.h"
#include <esp_system.h>
#include <new>

using Status = SaveAuthorityStatus;

namespace {
uint64_t candidateId(void *) {
  const uint64_t high = esp_random();
  return (high << 32) | esp_random();
}

const OwnershipProbe owners{inspectSavedOwnership};
}

#if TAMAPOKE_AUTHORITY_GAMEPLAY
GameplayPersistence gameplayPersistence;
RecoveryProvenance gameplayFixtureProvenance = RecoveryProvenance::Unknown;

void loadRecoveryDeviceSettings() {
  if (deviceSettingsLoad()) return;
  // Preferences can be recovered from a valid player record even when the
  // Pokemon/ownership pairing cannot be accepted. No game state is installed.
  PlayerState player;
  if (PlayerCheckpointStore{}.load(player).status == CheckpointStatus::Ok) {
    gLang = (Lang)player.language;
    audioRestoreSettings(player.sound, player.volume);
    return;
  }
  Preferences prefs;
  if (!prefs.begin(TAMAPOKE_SAVE_NAMESPACE, true)) return;
  const uint8_t language = prefs.getUChar("lang", LANG_EN);
  const uint8_t volume = prefs.getUChar("vol", 7);
  gLang = language < LANG_COUNT ? (Lang)language : LANG_EN;
  audioRestoreSettings(prefs.getBool("snd", true), volume <= 10 ? volume : 7);
  prefs.end();
}

int gameResetPending() {
  nvs_handle_t h;
  const auto opened = nvs_open(DEVICE_NAMESPACE, NVS_READONLY, &h);
  if (opened == ESP_ERR_NVS_NOT_FOUND) return 0;
  if (opened != ESP_OK) return -1;
  uint8_t marker = 0; size_t size = 1;
  const auto status = nvs_get_blob(h, "reset", &marker, &size);
  const bool absent = status == ESP_ERR_NVS_NOT_FOUND && nvs_find_key(h, "reset", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  nvs_close(h);
  if (absent) return 0;
  return status == ESP_OK && size == 1 && marker == 1 ? 1 : -1;
}

bool gameReset(bool physicallyConfirmed) {
  if (sdBackupActive) return false;
  if (physicallyConfirmed) {
    if (!deviceSettingsSave()) return false;
    nvs_handle_t h;
    if (nvs_open(DEVICE_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
    const uint8_t marker = 1;
    const bool ok = nvs_set_blob(h, "reset", &marker, 1) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) return false;
  }
  if (gameResetPending() != 1 || !collection.eraseGameData()) return false;
  nvs_handle_t h;
  if (nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = nvs_erase_all(h) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  if (!ok || nvs_open(DEVICE_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  ok = nvs_erase_key(h, "reset") == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok && gameResetPending() == 0;
}

bool GameplayPersistence::admitNormalBoot(bool legacyConsent) {
  if (started) return canMutate();
  storageStatus = collection.inspectBootStorage();
  if (storageStatus == COLLECTION_NOT_MOUNTED) {
    if (ownershipKeyState(SAVE_AUTHORITY_KEY_A) != OwnershipKeyState::Absent ||
        ownershipKeyState(SAVE_AUTHORITY_KEY_B) != OwnershipKeyState::Absent)
      existingSaveSeen = true;
    lastResult.status = Status::StorageRecoveryRequired;
    return false;
  }
  // Even damaged/pending authority must go through replay, never fresh setup
  // or legacy conversion. Replay verifies CRCs, generations and SD inventory
  // before accepting or completing a transaction.
  if (ownershipKeyState(SAVE_AUTHORITY_KEY_A) != OwnershipKeyState::Absent ||
      ownershipKeyState(SAVE_AUTHORITY_KEY_B) != OwnershipKeyState::Absent) {
    existingSaveSeen = true;
    return true;
  }
  SaveState state;
  lastResult = authority.inspect({inspectSavedOwnership}, state, SaveAuthority::Inspection::Boot);
  if (storageStatus != COLLECTION_OK) {
    existingSaveSeen = true;
    return false;
  }
  if (lastResult.status == Status::NewDevice) {
    if (existingSaveSeen) return fail(Status::StorageRecoveryRequired);
    return !TAMAPOKE_PERSONAL_TEST || legacyConsent;
  }
  existingSaveSeen = true;
  return legacyConsent && lastResult.status == Status::Legacy;
}

bool GameplayPersistence::beginNormal(Pet &pet, uint32_t (*readRtc)(), bool legacyConsent,
                                     void (*initializeFreshRtc)()) {
  if (!admitNormalBoot(legacyConsent)) return false;
  // Normal firmware authorizes replay from persisted authority, verified-empty
  // storage, or explicit legacy consent. MatchedFixture is the existing replay
  // capability; all structural/inventory barriers still execute inside begin.
  return begin(pet, RecoveryProvenance::MatchedFixture, readRtc, initializeFreshRtc);
}
#endif

bool GameplayPersistence::begin(Pet &pet, RecoveryProvenance provenance, uint32_t (*readRtc)(),
                                void (*initializeFreshRtc)()) {
  if (started) return canMutate();
  started = true;
  if (pet.prefs.opened) return fail(Status::InvalidTransition);
  rtc = readRtc;
  const uint32_t now = sampleClock();
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  fixture = provenance;
  const RecoveryOptions options{provenance, now, RecoveryScope::FullFixtureReplay};
#else
  const RecoveryOptions options{provenance, now, RecoveryScope::CheckpointsOnly};
#endif
  auto recovery = authority.replay(options);
  if (recovery.authority.status == Status::Legacy)
    recovery = authority.convertLegacy({provenance, now, RecoveryScope::CheckpointsOnly}, candidateId);
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  storageStatus = recovery.sd;
#endif
  lastResult = recovery.authority;

  const uint32_t nowMs = millis();
  SaveState next;
  Pet candidate;
  if (lastResult.status == Status::NewDevice) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
    if (existingSaveSeen) return fail(Status::StorageRecoveryRequired);
#endif
    if (!party.loadVerifiedRoster()) return fail(Status::OwnershipUnknown);
    if (!now && initializeFreshRtc) initializeFreshRtc();
    candidate.lastTick = nowMs;
    candidate.newEgg();
    setAnchor(next);
    if (!BootStateHydration::capture(candidate, next, nowMs)) return fail(Status::InvalidTransition);
    if (!commit(next, true)) return false;
  } else {
    if (!recovery.state) return fail(lastResult.status);
    next = *recovery.state;
    if (!party.loadVerifiedRoster()) return fail(Status::OwnershipUnknown);
    if (!BootStateHydration::install(candidate, next, nowMs)) return fail(Status::InvalidTransition);

    durableLife = next.lifecycle;
    durableGeneration = lastResult.authority.generation;
    latestRtc = max(durableLife.seenEpoch, now);
    // An uncorroborated anchor can be rebased from a verified later sample.
    // Only the recovery engine can authorize spending the prior interval.
    const auto plan = recovery.clock.value_or(planOffline(next, now, true));
    if (now > durableLife.seenEpoch) {
      // Spend this interval only alongside the checkpoint that moves its anchor.
      // Recovery publishes a clock only for a verified, certain predecessor.
      if (recovery.clock) next.player.farm.advance(now - durableLife.seenEpoch);
      const uint32_t elapsed = plan.activeTickMs + plan.elapsedRemainderSeconds * 1000UL;
      const uint32_t minutes = plan.minutes + elapsed / PET_TICK_MS;
      const uint32_t partial = elapsed % PET_TICK_MS;
      const bool wasEgg = candidate.isEgg();
      if (minutes) {
        candidate.applyOfflineMinutes(minutes);
        candidate.checkLearnGates();
      }
      if (wasEgg && !candidate.isEgg() && !assignHatchId(candidate)) return false;
      candidate.lastTick = nowMs - partial;
      candidate.lastSeenEpoch = plan.nextEpoch;
      next.lifecycle.seenEpoch = plan.nextEpoch;
      next.lifecycle.anchorUncertain = plan.anchorUncertain;
      if (!BootStateHydration::capture(candidate, next, nowMs)) return fail(Status::InvalidTransition);
      if (!commit(next)) return false;
    }
  }

#if TAMAPOKE_AUTHORITY_GAMEPLAY
  existingSaveSeen = true;
#endif
  pet = candidate;
  pet.lastSeenEpoch = durableLife.seenEpoch;
  BootStateHydration::installSettings(next.player);
  deviceSettingsLoad();
  active = &pet;
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  if (!acceptOwnership(OwnershipTransactions::projectParty(partyProfiles))) {
    active = nullptr;
    return false;
  }
  economy = next.player.economy;
  farm = next.player.farm;
  farmTick = nowMs;
  pet.prefs.checkpoints = this;
#endif
  return true;
}

uint32_t GameplayPersistence::sampleClock() {
  const uint32_t now = rtc ? rtc() : 0;
  if (now < WILD_MIN_EPOCH || now >= WILD_MAX_EPOCH || now < latestRtc) return 0;
  return latestRtc = now;
}

uint32_t GameplayPersistence::refreshClock() {
  if (!canMutate()) return 0;
  const uint32_t now = sampleClock();
  if (now) active->lastSeenEpoch = now;
  return now;
}

bool GameplayPersistence::setManualClock(uint32_t epoch) {
  if (!canMutate() || epoch < WILD_MIN_EPOCH || epoch >= WILD_MAX_EPOCH) return false;
  SaveState next;
  if (!capture(*active, next, millis())) return false;
  // A manual adjustment rebases the anchor; it never grants offline progress.
  next.lifecycle.seenEpoch = epoch;
  next.lifecycle.anchorUncertain = false;
  next.player.wildDueEpoch = 0;
  if (!commit(next)) return false;
  latestRtc = epoch;
  active->lastSeenEpoch = epoch;
  wildScheduler.restoreDeadline(0);
  return true;
}

void GameplayPersistence::setAnchor(SaveState &next) {
  const uint32_t now = sampleClock();
  next.lifecycle.seenEpoch = now ? now : durableLife.seenEpoch;
  next.lifecycle.anchorUncertain = !now;
}

bool GameplayPersistence::capture(const Pet &pet, SaveState &next, uint32_t nowMs) {
  next.player.language = gLang;
  next.player.sound = audioEnabled();
  next.player.volume = audioVolume();
  next.player.wildDueEpoch = wildScheduler.nextDue();
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  next.player.economy = economy;
  next.player.farm = farmView();
#endif
  setAnchor(next);
  return BootStateHydration::capture(pet, next, nowMs) || fail(Status::InvalidTransition);
}

bool GameplayPersistence::commit(const SaveState &next, bool initial) {
  if (writing || failed) return false;
  if (sdBackupActive) return fail(Status::WriteSuspended);
  const auto sd = collection.inspectBootStorage();
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  storageStatus = sd;
#endif
  if (sd != COLLECTION_OK) return fail(Status::StorageRecoveryRequired);
  writing = true;
  lastResult = initial ? authority.stageInitial(owners, next) : authority.stageChange(owners, next);
  if (lastResult.status == Status::Prepared) lastResult = authority.resume(owners);
  if (lastResult.status == Status::Committed) {
    SaveState verified;
    lastResult = authority.inspect(owners, verified, SaveAuthority::Inspection::Boot);
    if (lastResult.status == Status::Committed) {
      durableLife = verified.lifecycle;
      durableGeneration = lastResult.authority.generation;
    }
  }
  writing = false;
  if (lastResult.status != Status::Committed) return fail(lastResult.status);
  schedule.finished(true);
  return true;
}

bool GameplayPersistence::assignHatchId(Pet &candidate) {
  for (int attempt = 0; attempt < 64; ++attempt) {
    const auto id = candidateId(nullptr);
    if (!id) continue;
    const auto location = owners.inspect(owners.context, id).location;
    if (location == OwnerLocation::Unknown) return fail(Status::OwnershipUnknown);
    if (location == OwnerLocation::Absent) {
      candidate.liveCollectionId = id;
      return true;
    }
  }
  return fail(Status::IdentityUnavailable);
}

bool GameplayPersistence::hatch(Pet &egg) {
  if (&egg != active || !canMutate() || !egg.isEgg() || egg.awaitingStarter()) return false;
  markDirty();
  Pet candidate = egg;
  candidate.hatch();
  if (!assignHatchId(candidate)) return false;
  const uint32_t nowMs = millis();
  candidate.update(nowMs);
  SaveState next;
  if (!capture(candidate, next, nowMs) || !commit(next)) return false;
  egg = candidate;
  egg.lastSeenEpoch = durableLife.seenEpoch;
  return true;
}

void GameplayPersistence::markDirty() {
  if (canMutate()) schedule.markDirty(millis());
}

void GameplayPersistence::pump(bool idle) {
  if (schedule.due(millis(), idle)) saveNow();
}

bool GameplayPersistence::saveNow() {
  if (!canMutate()) return false;
  markDirty();
  SaveState next;
  if (!capture(*active, next, millis()) || !commit(next)) return false;
  if (!durableLife.anchorUncertain) active->lastSeenEpoch = durableLife.seenEpoch;
  return true;
}

#if TAMAPOKE_AUTHORITY_GAMEPLAY
bool GameplayPersistence::prepareClockChange() {
  if (!canMutate()) return false;
  if (!farm.started) return true;
  // If power fails between the hardware RTC write and its readback, do not
  // spend the adjustment as offline growth on the next boot.
  SaveState next;
  if (!capture(*active, next, millis())) return false;
  next.lifecycle.anchorUncertain = true;
  return commit(next);
}

const FarmState &GameplayPersistence::farmView() {
  // Monotonic elapsed time while running (including ESP light sleep). Changing
  // the wall clock must never mature a crop. Keep sub-second time across saves.
  const uint32_t seconds = (millis() - farmTick) / 1000;
  if (seconds) {
    farm.advance(seconds);
    farmTick += seconds * 1000;
  }
  return farm;
}

FarmResult GameplayPersistence::farmWorker(uint64_t id, PokemonSnapshot &out) const {
  if (!canMutate() || sdBackupActive || !sdReady) return FarmResult::Storage;
  if (!id || id == active->liveCollectionId) return FarmResult::Missing;
  const auto status = collection.readSnapshot(id, out);
  if (status == COLLECTION_NOT_FOUND) return FarmResult::Missing;
  if (status != COLLECTION_OK || out.id != id) return FarmResult::Storage;
  const auto location = OwnershipTransactions::storedLocation(out);
  if (location == OwnerLocation::Party) return FarmResult::Missing;
  return location == OwnerLocation::Collection ? FarmResult::Ok : FarmResult::Storage;
}

FarmResult GameplayPersistence::farmAction(FarmAction action, uint8_t index, uint64_t value) {
  using Result = FarmResult;
  if (!canMutate() || sdBackupActive || !sdReady) return Result::Storage;
  if (index >= FARM_PLOTS) return Result::Invalid;
  SaveState next;
  Pet candidate = *active;
  if (!capture(candidate, next, millis())) return Result::Storage;
  auto &f = next.player.farm;
  auto &p = f.plots[index];
  PokemonSnapshot worker;
  switch (action) {
    case FarmAction::Plant:
      if (p.crop || !value || value > FARM_TYPES) return Result::Invalid;
      p.crop = uint8_t(value);
      p.remaining = BERRIES[p.crop - 1].seconds;
      break;
    case FarmAction::Assign:
    case FarmAction::Move: {
      if (action == FarmAction::Move && !value) return Result::Invalid;
      if (value) {
        auto status = farmWorker(value, worker);
        if (status != Result::Ok) return status;
        FarmPlot *source = nullptr;
        for (auto &other : f.plots) if (other.worker == value) source = &other;
        if (source == &p || (source && action != FarmAction::Move)) return Result::Busy;
        if (action == FarmAction::Move) {
          if (!source) return Result::Missing;
          source->worker = 0;
        }
      }
      p.worker = value;
      break;
    }
    case FarmAction::Harvest: {
      if (!p.ready()) return Result::Invalid;
      auto &count = f.stock[p.crop - 1];
      const auto status = p.worker ? farmWorker(p.worker, worker) : Result::Missing;
      if (status == Result::Storage) return status;
      const unsigned yieldCount = status == Result::Ok ? 3 : 2;
      if (count + yieldCount > BAG_STACK_MAX) return Result::Full;
      count += yieldCount;
      if (status == Result::Missing) p.worker = 0;
      p.crop = 0;
      break;
    }
    case FarmAction::Feed:
      if (index >= FARM_TYPES || !f.stock[index]) return Result::Invalid;
      if (active->isEgg() || active->sleeping || active->frozen) return Result::Asleep;
      if (active->fullness >= 100) return Result::Full;
      candidate.feedBerry(index);
      if (!BootStateHydration::capture(candidate, next, millis())) return Result::Storage;
      --f.stock[index];
      break;
    case FarmAction::Sell: {
      if (index >= FARM_TYPES || !value || value > f.stock[index]) return Result::Invalid;
      auto &wallet = next.player.economy.wallet;
      const uint32_t revenue = value * BERRIES[index].price;
      if (revenue > WALLET_CAP - wallet) return Result::Full;
      wallet += revenue;
      f.stock[index] -= uint8_t(value);
      break;
    }
    default: return Result::Invalid;
  }
  f.started = true;
  next.player.economy.checkpointV2 = true;
  if (!commit(next)) return Result::Storage;
  farm = f;
  economy = next.player.economy;
  *active = candidate;
  active->lastSeenEpoch = durableLife.seenEpoch;
  return Result::Ok;
}

void GameplayPersistence::recordSteps(uint8_t steps) {
  if (!canMutate() || !steps || (economy.steps == UINT32_MAX && economy.wallet == WALLET_CAP)) return;
  economy.steps += min<uint32_t>(steps, UINT32_MAX - economy.steps);
  economy.wallet += min<uint32_t>(steps, WALLET_CAP - economy.wallet);
  economy.checkpointV2 = true;
  markDirty();
}

bool GameplayPersistence::commitEconomy(const PlayerEconomy &next, const Pet &candidate) {
  SaveState wanted;
  if (!capture(candidate, wanted, millis())) return false;
  wanted.player.economy = next;
  wanted.player.economy.checkpointV2 |= !(next == economy);
  if (!commit(wanted)) return false;
  economy = wanted.player.economy;
  active->lastSeenEpoch = durableLife.seenEpoch;
  return true;
}

bool GameplayPersistence::buyItem(ItemKey item) {
  if (!canMutate() || !validItem(item)) return false;
  const auto price = ITEMS[item].price;
  if (!price || price > economy.wallet || economy.bag[item] >= BAG_STACK_MAX) return false;
  auto next = economy;
  next.wallet -= price;
  ++next.bag[item];
  return commitEconomy(next, *active);
}

bool GameplayPersistence::spendBattleItem(ItemKey item) {
  if (!canMutate() || !validItem(item) || !economy.bag[item] || ITEMS[item].use == ItemUse::Training)
    return false;
  auto next = economy;
  --next.bag[item];
  return commitEconomy(next, *active);
}

bool GameplayPersistence::useTrainingItem(ItemKey item) {
  if (!canMutate() || !validItem(item) || ITEMS[item].use != ItemUse::Training || !economy.bag[item]) return false;
  Pet candidate = *active;
  if (!candidate.rewardTrainingStat(ITEMS[item].amount, item - IT_PROTEIN)) return false;
  auto next = economy;
  --next.bag[item];
  if (!commitEconomy(next, candidate)) return false;
  *active = candidate;
  active->lastSeenEpoch = durableLife.seenEpoch;
  return true;
}

static ItemKey grantExploreDrop(PlayerEconomy &next, uint32_t roll, uint16_t excluded) {
  uint32_t total = 0;
  for (uint8_t i = 1; i < ITEM_COUNT; ++i)
    if (!(excluded & (1u << i)) && next.bag[i] < BAG_STACK_MAX) total += ITEMS[i].dropWeight;
  if (!total) return ITEM_NONE;
  roll %= total;
  for (uint8_t i = 1; i < ITEM_COUNT; ++i) {
    if ((excluded & (1u << i)) || next.bag[i] >= BAG_STACK_MAX) continue;
    if (roll < ITEMS[i].dropWeight) {
      ++next.bag[i];
      return static_cast<ItemKey>(i);
    }
    roll -= ITEMS[i].dropWeight;
  }
  return ITEM_NONE;
}

void GameplayPersistence::applyBattleExp(Pet &candidate, uint16_t grant) {
  if (!grant) return;
  candidate.battleExp += grant;
  candidate.checkLearnGates();
  candidate.checkMedals(false);
}

bool GameplayPersistence::settleWildWin(bool rewardActive, bool explore, bool hard,
                                         uint8_t foeLevel, uint16_t &exp, uint16_t &money,
                                         ItemKey (&drops)[3]) {
  exp = money = 0;
  if (!canMutate()) return false;
  Pet candidate = *active;
  const uint16_t earned = rewardActive ? candidate.battleExpGrant(BATTLE_EXP_WILD_NORMAL) : 0;
  applyBattleExp(candidate, earned);
  auto next = economy;
  // Squithy awards one normal or two hard drops, with a 30% bonus roll.
  const uint8_t count = explore ? 1 + hard + (esp_random() % 100 < 30) : 0;
  uint16_t used = 0;
  for (uint8_t i = 0; i < count; ++i) {
    const auto item = grantExploreDrop(next, esp_random(), used);
    if (item == ITEM_NONE) break;
    drops[i] = item;
    used |= 1u << item;
  }
  const uint16_t reward = min<uint32_t>(10U + 2U * foeLevel, WALLET_CAP - next.wallet);
  next.wallet += reward;
  if ((used || earned || reward) && !commitEconomy(next, candidate)) return false;
  money = reward;
  *active = candidate;
  active->lastSeenEpoch = durableLife.seenEpoch;
  exp = earned;
  return true;
}

bool GameplayPersistence::settleGymWin(const Pet &candidate, uint8_t foeLevel, uint16_t &money) {
  money = 0;
  if (!canMutate()) return false;
  auto next = economy;
  const uint16_t reward = min<uint32_t>(100U + 5U * foeLevel, WALLET_CAP - next.wallet);
  next.wallet += reward;
  if (!commitEconomy(next, candidate)) return false;
  money = reward;
  return true;
}

void GameplayPersistence::prepareRecoveryRetry() {
  if (canMutate() || endingInProgress() || writing) return;
  // Discard only the failed in-memory reader. Persisted intents remain the
  // sole authority and are inspected/replayed by the normal boot path.
  const bool protectExisting = existingSaveSeen || ready();
  this->~GameplayPersistence();
  new (this) GameplayPersistence;
  existingSaveSeen = protectExisting;
}

RecoveryOptions GameplayPersistence::ownershipOptions() {
  return {fixture, sampleClock()};
}

bool GameplayPersistence::acceptOwnership(const OwnershipResult &result) {
  if (result.committed()) return true;
  Serial.printf("OWNERSHIP: status=%u SD=%s key=%s\n",
                (unsigned)result.status, collectionStatusName(result.sd), result.key ? result.key : "-");
  if (ownershipKeyState(OWNERSHIP_JOURNAL_KEY) == OwnershipKeyState::Absent &&
      (result.status == Status::InvalidTransition || result.status == Status::OwnershipConfirmationRequired ||
       (result.sd == COLLECTION_UNSUPPORTED_VERSION && !result.key))) return false;
  storageStatus = result.sd;
  lastResult.key = result.key;
  return fail(result.status);
}

bool GameplayPersistence::reloadOwnership(bool installPet) {
  SaveState state;
  lastResult = authority.inspect(owners, state, SaveAuthority::Inspection::Boot);
  if (lastResult.status != Status::Committed) return fail(lastResult.status);
  if (!acceptOwnership(OwnershipTransactions::projectParty(partyProfiles))) return false;
  if (installPet && !BootStateHydration::install(*active, state, millis()))
    return fail(Status::InvalidTransition);
  durableLife = state.lifecycle;
  economy = state.player.economy;
  durableGeneration = lastResult.authority.generation;
  active->lastSeenEpoch = durableLife.seenEpoch;
  schedule.finished(true);
  return true;
}

bool GameplayPersistence::startEnding(Pet &pet, Ending ending, bool earlyRetire) {
  if (&pet != active || !canMutate() || pet.isEgg() || pet.frozen || pet.ceremony != CER_NONE) return false;
  if (!saveNow()) return false;
  Pet egg = pet;
  egg.lastEnd = static_cast<uint8_t>(earlyRetire ? Ending::Release : ending);
  egg.retirePending = earlyRetire;
  egg.checkpointEggRegion.reset();
  egg.lastTick = millis();
  egg.newEgg();
  SaveState next;
  if (!capture(egg, next, egg.lastTick)) return false;
  OwnershipTransactions coordinator(authority);
  writing = true;
  const auto result = coordinator.stageEnding(next.lifecycle, ending, earlyRetire, ownershipOptions());
  writing = false;
  if (result.status != Status::Prepared) return acceptOwnership(result);
  endingTransaction = result.transaction;
  pet.ceremony = static_cast<uint8_t>(ending);
  pet.retirePending = earlyRetire;
  pet.ceremonyUntil = millis() + CEREMONY_MS;
  if (ending != Ending::Runaway) pet.heartUntil = pet.ceremonyUntil;
  sfxPlay(SFX_BYE);
  return true;
}

bool GameplayPersistence::finishEnding(Pet &pet) {
  if (&pet != active || !endingInProgress()) return false;
  OwnershipTransactions coordinator(authority);
  const auto result = coordinator.replay(ownershipOptions());
  if (!acceptOwnership(result)) return false;
  if (result.transaction != endingTransaction) return fail(Status::ReferenceMismatch);
  if (!reloadOwnership(true)) return false;
  if (!pet.isEgg()) return fail(Status::ReferenceMismatch);
  endingTransaction = 0;
  return true;
}

bool GameplayPersistence::captureWild(const PartyMon &wild, uint64_t &id, bool rewardActive, uint16_t &exp,
                                      ItemKey ball) {
  exp = 0;
  if (ball != ITEM_NONE && (!itemIsBall(ball) || !economy.bag[ball])) return false;
  if (!canMutate() || !saveNow()) return false;
  if (!id) {
    for (int attempt = 0; attempt < 64 && !id; ++attempt) {
      const auto candidate = candidateId(nullptr);
      if (!candidate || candidate == active->liveCollectionId) continue;
      const auto location = owners.inspect(owners.context, candidate).location;
      if (location == OwnerLocation::Unknown) return fail(Status::OwnershipUnknown);
      if (location == OwnerLocation::Absent) id = candidate;
    }
    if (!id) return fail(Status::IdentityUnavailable);
  }
  PokemonSnapshot caught;
  if (initializeCaptureSnapshot(id, wild, caught) != SnapshotStatus::Ok)
    return fail(Status::InvalidTransition);
  const uint16_t grant = rewardActive ? active->battleExpGrant(BATTLE_EXP_WILD_CAPTURE) : 0;
  Pet candidate = *active;
  OwnershipTransactions coordinator(authority);
  OwnershipResult result;
  if (grant || ball != ITEM_NONE) {
    applyBattleExp(candidate, grant);
    PokemonSnapshot rewarded;
    // The settlement changes rewards only. Use the same partial-minute
    // sample as the committed base if the clock advanced during NVS I/O.
    SaveState base;
    const auto root = authority.inspect(owners, base, SaveAuthority::Inspection::Boot);
    if (root.status != Status::Committed || !base.pokemon) return fail(Status::ReferenceMismatch);
    if (candidate.captureCheckpointSnapshot(candidate.lastTick + base.pokemon->care->activeTickMs, rewarded)
        != SnapshotStatus::Ok) return fail(Status::InvalidTransition);
    writing = true;
    result = coordinator.settleCapture(caught, rewarded, ownershipOptions(), ball);
  } else {
    writing = true;
    result = coordinator.storeCapture(caught, ownershipOptions());
  }
  writing = false;
  if (!acceptOwnership(result) || !reloadOwnership(false)) return false;
  *active = candidate;
  active->lastSeenEpoch = durableLife.seenEpoch;
  exp = grant;
  return true;
}

OwnershipResult GameplayPersistence::editStorage(OwnershipOperation operation, uint8_t slot, uint64_t id) {
  if (!canMutate()) return {Status::WriteSuspended};
  OwnershipTransactions coordinator(authority);
  const auto options = ownershipOptions();
  OwnershipResult result;
  writing = true;
  switch (operation) {
    case OwnershipOperation::Deposit: result = coordinator.deposit(slot, options); break;
    case OwnershipOperation::Withdraw: result = coordinator.withdraw(id, slot, options); break;
    case OwnershipOperation::Exchange: result = coordinator.exchange(id, slot, options); break;
    case OwnershipOperation::RemoveParty:
    case OwnershipOperation::RemoveCollection: result = coordinator.remove(slot, id, options); break;
    default: break;
  }
  writing = false;
  if (acceptOwnership(result) && !acceptOwnership(OwnershipTransactions::projectParty(partyProfiles)))
    return {lastResult.status, COLLECTION_OK, lastResult.key};
  return result;
}

OwnershipResult GameplayPersistence::activate(uint64_t id, uint8_t source, bool abandonEgg) {
  if (!canMutate()) return {Status::WriteSuspended};
  if (active->isEgg() && !abandonEgg) return {Status::OwnershipConfirmationRequired};
  if (!id || active->frozen) return {Status::InvalidTransition};
  PokemonSnapshot selected;
  if (source == OWNERSHIP_COLLECTION) {
    const auto status = collection.readSnapshot(id, selected);
    if (status != COLLECTION_OK) return {Status::StorageRecoveryRequired, status};
  } else {
    const auto ready = OwnershipTransactions::readParty(source, selected);
    if (!ready.committed()) return ready;
    if (selected.id != id) return {Status::OwnershipConflict};
  }
  if (!selected.care) return {Status::InvalidTransition, COLLECTION_UNSUPPORTED_VERSION};
  if (!saveNow()) return {lastResult.status};
  OwnershipTransactions coordinator(authority);
  writing = true;
  const auto result = coordinator.activate(id, source, ownershipOptions(), abandonEgg);
  writing = false;
  if (acceptOwnership(result) && !reloadOwnership(true)) return {lastResult.status};
  return result;
}
#endif

bool GameplayPersistence::fail(Status status) {
  lastResult.status = status;
  schedule.finished(false);
  failed = true;
  Serial.printf("AUTHORITY SAVE: %s (status=%u key=%s)\n", diagnostic(),
                (unsigned)status, lastResult.key ? lastResult.key : "-");
  if (lastResult.key && !strcmp(lastResult.key, "pmeta")) Party::reportSavedRoster();
  return false;
}

const char *GameplayPersistence::diagnostic() const {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  if (needsPersonalConsent()) return "PERSONAL TEST START REQUIRED";
  if (lastResult.status == Status::Legacy) return "LEGACY CONVERSION REQUIRED";
  if (lastResult.authority.status == CheckpointStatus::UnsupportedVersion ||
      lastResult.player.status == CheckpointStatus::UnsupportedVersion ||
      lastResult.pokemon.status == CheckpointStatus::UnsupportedVersion ||
      storageStatus == COLLECTION_UNSUPPORTED_VERSION) return "UNSUPPORTED SAVE VERSION";
  if (storageStatus == COLLECTION_FULL) return "Free space on the paired SD card, then reboot";
  if (storageStatus == COLLECTION_NOT_MOUNTED || storageStatus == COLLECTION_READ_ONLY)
    return "SD CARD MISSING OR READ ONLY";
  if (storageStatus == COLLECTION_IO_ERROR) return "CHECK PAIRED SD CARD";
  if (storageStatus == COLLECTION_CORRUPT) return "COLLECTION RECORD CORRUPT";
#endif
  switch (lastResult.status) {
    case Status::ProvenanceUnknown: return "Verify the paired NVS and SD data";
    case Status::CheckpointError: return "CHECKPOINT VERIFICATION FAILED";
    case Status::OrphanCheckpoints:
    case Status::ReferenceMismatch: return "SAVE CHECKPOINTS MISMATCH";
    case Status::LegacyInvalid: return "LEGACY SAVE INVALID";
    case Status::OwnershipUnknown:
    case Status::OwnershipConflict: return "STORAGE MISMATCH";
    case Status::StorageRecoveryRequired: return "SAVE RECOVERY REQUIRED";
    case Status::TransferPending:
    case Status::TransferInvalid:
    case Status::FarewellPending:
    case Status::FarewellInvalid:
    case Status::OwnershipPending:
    case Status::OwnershipJournalInvalid:
    case Status::LifecyclePending: return "Resolve the ownership or ending journal before gameplay";
    default: return !canMutate() ? "SAVE RECOVERY REQUIRED" : "Checkpoint gameplay ready";
  }
}

#if defined(ARDUINO_ARCH_ESP32)
// The validation link roots this table with -u. No firmware code reads it.
struct GameplaySaveLink {
  decltype(&GameplayPersistence::begin) begin;
  decltype(&GameplayPersistence::pump) pump;
  decltype(&GameplayPersistence::saveNow) save;
  decltype(&GameplayPersistence::hatch) hatch;
};
extern "C" const GameplaySaveLink tamapoke_gameplay_save_link = {
  &GameplayPersistence::begin, &GameplayPersistence::pump,
  &GameplayPersistence::saveNow, &GameplayPersistence::hatch
};
#endif
#endif
