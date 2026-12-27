#pragma once
#include "save_authority.h"
#if TAMAPOKE_AUTHORITY_GAMEPLAY
#include "ownership.h"
#endif

#if TAMAPOKE_AUTHORITY_RECOVERY
class Pet;

// -1 means the reset marker could not be read; never treat that as blank data.
int gameResetPending();
bool gameReset(bool physicallyConfirmed = false);
void loadRecoveryDeviceSettings();

// One instance per boot, called from the sketch's setup and loop thread.
class GameplayPersistence {
public:
  bool begin(Pet &pet, RecoveryProvenance provenance, uint32_t (*readRtc)(),
             void (*initializeFreshRtc)() = nullptr);
  void markDirty();
  void pump(bool idle);
  bool saveNow();
  bool hatch(Pet &egg);
  uint32_t refreshClock();
  bool setManualClock(uint32_t epoch);

  bool ready() const { return active != nullptr; }
  bool canMutate() const {
    return ready() && !failed && !writing
#if TAMAPOKE_AUTHORITY_GAMEPLAY
      && !endingInProgress()
#endif
      ;
  }
  bool pending() const { return schedule.pending(); }
  uint32_t generation() const { return durableGeneration; }
  const SaveAuthorityResult &result() const { return lastResult; }
  const char *diagnostic() const;

#if TAMAPOKE_AUTHORITY_GAMEPLAY
  // Read-only admission check. A durable authority intent is sufficient to
  // retry the existing recovery engine; it is never a second activation flag.
  bool admitNormalBoot(bool legacyConsent = false);
  bool beginNormal(Pet &pet, uint32_t (*readRtc)(), bool legacyConsent = false,
                   void (*initializeFreshRtc)() = nullptr);
  bool needsLegacyConsent() const { return !started && lastResult.status == SaveAuthorityStatus::Legacy; }
  bool needsPersonalConsent() const {
    return TAMAPOKE_PERSONAL_TEST && !started && lastResult.status == SaveAuthorityStatus::NewDevice;
  }
  const PlayerEconomy &playerEconomy() const { return economy; }
  bool prepareClockChange();
  const FarmState &farmView();
  FarmResult farmWorker(uint64_t id, PokemonSnapshot &out) const;
  FarmResult farmAction(FarmAction action, uint8_t index, uint64_t value = 0);
  void recordSteps(uint8_t steps);
  bool buyItem(ItemKey item);
  bool spendBattleItem(ItemKey item);
  bool useTrainingItem(ItemKey item);
  bool settleWildWin(bool rewardActive, bool explore, bool hard, uint8_t foeLevel,
                     uint16_t &exp, uint16_t &money, ItemKey (&drops)[3]);
  bool settleGymWin(const Pet &candidate, uint8_t foeLevel, uint16_t &money);
  void prepareRecoveryRetry();
  bool endingInProgress() const { return endingTransaction && !failed; }
  bool startEnding(Pet &pet, Ending ending, bool earlyRetire = false);
  bool finishEnding(Pet &pet);
  bool captureWild(const PartyMon &wild, uint64_t &id, bool rewardActive, uint16_t &exp,
                   ItemKey ball = ITEM_NONE);
  OwnershipResult editStorage(OwnershipOperation operation, uint8_t slot, uint64_t id = 0);
  OwnershipResult activate(uint64_t id, uint8_t source, bool abandonEgg = false);
  const PartyMon &partyProfile(uint8_t slot) const { return partyProfiles[slot]; }
#endif

private:
  bool commit(const SaveState &next, bool initial = false);
  bool capture(const Pet &pet, SaveState &next, uint32_t nowMs);
  bool fail(SaveAuthorityStatus status);
  bool assignHatchId(Pet &candidate);
  uint32_t sampleClock();
  void setAnchor(SaveState &next);

#if TAMAPOKE_AUTHORITY_GAMEPLAY
  bool acceptOwnership(const OwnershipResult &result);
  bool reloadOwnership(bool installPet);
  bool commitEconomy(const PlayerEconomy &next, const Pet &candidate);
  static void applyBattleExp(Pet &candidate, uint16_t grant);
  RecoveryOptions ownershipOptions();
  RecoveryProvenance fixture = RecoveryProvenance::Unknown;
  CollectionStatus storageStatus = COLLECTION_OK;
  PartyMon partyProfiles[PARTY_SLOTS];
  PlayerEconomy economy;
  FarmState farm;
  uint32_t farmTick = 0;
  uint32_t endingTransaction = 0;
  bool existingSaveSeen = false;
#endif

  SaveAuthority authority;
  CheckpointSchedule schedule;
  SaveAuthorityResult lastResult;
  LifecycleState durableLife;
  Pet *active = nullptr;
  uint32_t (*rtc)() = nullptr;
  uint32_t latestRtc = 0;
  uint32_t durableGeneration = 0;
  bool started = false;
  bool failed = false;
  bool writing = false;
};

#if TAMAPOKE_AUTHORITY_GAMEPLAY
extern GameplayPersistence gameplayPersistence;
// Set by the harness after establishing that NVS and SD are a matched fixture.
extern RecoveryProvenance gameplayFixtureProvenance;
#endif
#endif
