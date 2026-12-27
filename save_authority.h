#pragma once
#include "authority_config.h"
#include "player_checkpoint.h"
#include "pokemon_checkpoint.h"
#include "collection.h"

inline constexpr char SAVE_AUTHORITY_KEY_A[] = "svcp_a";
inline constexpr char SAVE_AUTHORITY_KEY_B[] = "svcp_b";
constexpr size_t SAVE_AUTHORITY_COMMIT_BYTES = 88;
constexpr size_t SAVE_AUTHORITY_INTENT_BYTES = 530;
constexpr size_t SAVE_AUTHORITY_INTENT_V2_BYTES = SAVE_AUTHORITY_INTENT_BYTES +
    PLAYER_PAYLOAD_V2_BYTES - PLAYER_PAYLOAD_BYTES;
constexpr size_t SAVE_AUTHORITY_INTENT_V3_BYTES = SAVE_AUTHORITY_INTENT_BYTES +
    PLAYER_PAYLOAD_V3_BYTES - PLAYER_PAYLOAD_BYTES;
constexpr size_t LIFECYCLE_REGIONS = 8;

enum class ActiveKind : uint8_t { Egg = 1, Pokemon = 2 };
enum class Ending : uint8_t { None, Farewell, Runaway, Release };

struct LifecycleState {
  ActiveKind kind = ActiveKind::Egg;
  Ending lastEnd = Ending::None;
  Ending ending = Ending::None;  // Active ending in progress, or the reason for a pending handover.
  uint32_t seenEpoch = 0;
  bool anchorUncertain = false;  // Active progress was captured without a corresponding valid RTC.
  bool frozen = false, retirePending = false, handover = false;
  int16_t eggTarget = 0;
  int16_t eggByRegion[LIFECYCLE_REGIONS] = {};
  uint16_t eggTickMs = 0;
  uint8_t eggAge = 0, eggTaps = 0, eggRegion = 0, eggEvoPenalty = 0, inheritedBond = 0;
  bool eggShiny = false, starterPick = false;
};

struct SaveState {
  PlayerState player;
  LifecycleState lifecycle;
  // For an egg with a pending handover this belongs to the handover.
  // It must never be installed as the active Pokémon.
  std::optional<PokemonSnapshot> pokemon;
};

enum class OwnerLocation : uint8_t { Unknown, Absent, Party, Collection, Duplicate };
struct OwnerEvidence {
  OwnerLocation location = OwnerLocation::Unknown;
  CollectionRecord record;
};
struct OwnershipProbe {
  // ID 0 asks whether storage is verified empty, for first initialization.
  // Other IDs require checked Party, legacy box and SD evidence. Party or
  // Collection returns the stored profile. Invoke under the storage lock.
  OwnerEvidence (*inspect)(void *, uint64_t) = nullptr;
  void *context = nullptr;
};

// Read-only adapter for checked on-device storage. Supplied explicitly to the
// dormant authority API. Tests can give it isolated fixtures instead.
OwnerEvidence inspectSavedOwnership(void *, uint64_t id);
CollectionRecord checkpointBankedProfile(const PokemonSnapshot &snapshot);

enum class SaveAuthorityStatus : uint8_t {
  NewDevice, Legacy, Committed, Prepared, HandoverPending, HandoverStored,
  CheckpointError, OrphanCheckpoints, ReferenceMismatch, LegacyInvalid, LegacyChanged,
  TransferPending, TransferInvalid, FarewellPending, FarewellInvalid,
  OwnershipUnknown, OwnershipConflict, InvalidTransition, IdentityUnavailable,
  PersistenceFailed, WriteSuspended,
  ProvenanceUnknown, StorageRecoveryRequired, LifecyclePending,
  OwnershipPending, OwnershipJournalInvalid, OwnershipConfirmationRequired,
};

enum class LegacyIvSource : uint8_t { NoneRecorded, Genes, IndividualValues };

struct SaveAuthorityResult {
  SaveAuthorityStatus status = SaveAuthorityStatus::CheckpointError;
  CheckpointResult authority;
  CheckpointResult player;
  CheckpointResult pokemon;
  const char *key = nullptr;  // Invalid legacy field, journal or checkpoint, when available.
  uint64_t identity = 0;
  OwnerLocation owner = OwnerLocation::Unknown;
  LegacyIvSource legacyIv = LegacyIvSource::NoneRecorded;
};

#if TAMAPOKE_AUTHORITY_RECOVERY
struct RecoveryOptions;
struct RecoveryResult;
#endif

// Detached Phase 1C-B API. Use one instance per boot with serialized NVS/SD
// access. Standalone checkpoint writers must be idle while authority owns them.
class SaveAuthority {
public:
  // Only Legacy, Committed and the two Handover results populate out.
  // Prepared is a recovery barrier, with no active creature exposed.
  enum class Inspection : uint8_t { Normal, Boot };
  SaveAuthorityResult inspect(OwnershipProbe owners, SaveState &out,
                              Inspection inspection = Inspection::Normal) const;
  SaveAuthorityResult stageInitial(OwnershipProbe owners, const SaveState &initial);
  SaveAuthorityResult stageMigration(OwnershipProbe owners, uint64_t (*candidateId)(void *),
                                     void *context = nullptr);
  SaveAuthorityResult stageChange(OwnershipProbe owners, const SaveState &next);
  SaveAuthorityResult resume(OwnershipProbe owners);

#if TAMAPOKE_AUTHORITY_RECOVERY
  RecoveryResult replay(const RecoveryOptions &options);
  RecoveryResult convertLegacy(const RecoveryOptions &options,
                               uint64_t (*candidateId)(void *), void *context = nullptr);
#endif

private:
#if TAMAPOKE_AUTHORITY_RECOVERY
  friend class OwnershipTransactions;
  SaveAuthorityResult ownershipAuthority(uint8_t baseSlot, uint32_t baseGeneration, uint32_t baseChecksum,
                                         const PokemonSnapshot *outgoing, const PokemonSnapshot *incoming,
                                         const LifecycleState *next, bool captureReward, ItemKey ball,
                                         bool apply, SaveState &state);
#endif
  SaveAuthorityResult stage(OwnershipProbe owners, const SaveState &next,
                            const SaveAuthorityResult &current, const SaveState *before,
                            bool ownership = false);
  SaveAuthorityResult inspectWithJournals(OwnershipProbe owners, SaveState &out,
                                         Inspection inspection, const struct TransferJournalEvidence &,
                                         bool ownership = false) const;
  SaveAuthorityResult resumeWithJournals(OwnershipProbe owners, const struct TransferJournalEvidence &,
                                        bool strict, bool ownership = false);
  CheckpointWire::Writer writer;
};

struct OfflinePlan {
  uint32_t minutes = 0;
  uint32_t nextEpoch = 0;
  uint16_t activeTickMs = 0;
  uint8_t elapsedRemainderSeconds = 0;
  bool anchorUncertain = false;
  uint32_t lastTickMs(uint32_t nowMs) const { return nowMs - activeTickMs; }
};

// Plan from the authoritative active state's anchor. Publish the new anchor
// and the result of catch-up together. Explicit clock sets/activation rebase.
OfflinePlan planOffline(const SaveState &state, uint32_t nowEpoch, bool rebase = false);

#if TAMAPOKE_AUTHORITY_RECOVERY
enum class RecoveryProvenance : uint8_t { Unknown, MatchedFixture };
enum class RecoveryScope : uint8_t { FullFixtureReplay, CheckpointsOnly };
struct RecoveryOptions {
  // Match established outside the protocol by the isolated fixture. A
  // mount, successful decode or identical ID alone cannot establish it.
  RecoveryProvenance provenance = RecoveryProvenance::Unknown;
  uint32_t verifiedRtcEpoch = 0;
  RecoveryScope scope = RecoveryScope::FullFixtureReplay;
};

struct RecoveryResult {
  SaveAuthorityResult authority;
  CollectionStatus sd = COLLECTION_OK;
  std::optional<SaveState> state;
  std::optional<OfflinePlan> clock;
};
#endif

class CheckpointSchedule {
public:
  void markDirty(uint32_t nowMs);
  bool due(uint32_t nowMs, bool idle) const;
  void finished(bool verified);
  bool pending() const { return dirty; }

private:
  uint32_t dirtySince = 0;
  bool dirty = false;
  bool suspended = false;
};
