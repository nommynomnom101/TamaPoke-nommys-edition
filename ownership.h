#pragma once
#include "save_authority.h"

inline constexpr char OWNERSHIP_JOURNAL_KEY[] = "own_tx";
inline constexpr char OWNERSHIP_ROSTER_KEY[] = "own_roster";
constexpr size_t OWNERSHIP_ROSTER_BYTES = 124;
constexpr size_t OWNERSHIP_JOURNAL_BYTES = 380;

// A read failure is distinct from verified absence.
enum class OwnershipKeyState : uint8_t { Absent, Present, Unreadable };
OwnershipKeyState ownershipKeyState(const char *key);
inline bool versionedOwnershipPresent() {
  return ownershipKeyState(OWNERSHIP_JOURNAL_KEY) != OwnershipKeyState::Absent ||
         ownershipKeyState(OWNERSHIP_ROSTER_KEY) != OwnershipKeyState::Absent;
}

#if TAMAPOKE_AUTHORITY_RECOVERY
#if defined(TAMAPOKE_HOST_RECOVERY) || TAMAPOKE_AUTHORITY_GAMEPLAY
inline constexpr bool OWNERSHIP_WRITES_ENABLED = true;
#else
inline constexpr bool OWNERSHIP_WRITES_ENABLED = false;
#endif
enum class OwnershipOperation : uint8_t {
  Deposit = 1, Withdraw, Exchange, BankActive, Activate, Capture, EndActive,
  SettleCapture, ActivateFromEgg, DiscardActive, RemoveParty, RemoveCollection
};
constexpr uint8_t OWNERSHIP_COLLECTION = 0xff;
constexpr uint8_t OWNERSHIP_FIRST_FREE = 0xfe;

// For a freshly generated wild encounter only. Legacy banked records have
// unknown historical care and must remain v1.
SnapshotStatus initializeCaptureSnapshot(uint64_t id, const PartyMon &wild, PokemonSnapshot &out);

struct OwnershipResult {
  SaveAuthorityStatus status = SaveAuthorityStatus::InvalidTransition;
  CollectionStatus sd = COLLECTION_OK;
  const char *key = nullptr;
  uint32_t transaction = 0;
  bool committed() const { return status == SaveAuthorityStatus::Committed; }
};

// Serialized host-only mutation entry points. Use a fresh SaveAuthority and
// coordinator after a failed write. Read APIs refuse to publish pending state.
class OwnershipTransactions {
public:
  explicit OwnershipTransactions(SaveAuthority &authority) : authority(authority) {}
  OwnershipResult deposit(uint8_t slot, const RecoveryOptions &options);
  OwnershipResult withdraw(uint64_t id, uint8_t slot, const RecoveryOptions &options);
  OwnershipResult exchange(uint64_t id, uint8_t slot, const RecoveryOptions &options);
  // Bank to an empty slot or Collection and install an already selected egg.
  // An ending supplies Farewell or Release and an egg with the matching lastEnd.
  OwnershipResult bankActive(uint8_t destination, const LifecycleState &egg,
                             const RecoveryOptions &options, Ending ending = Ending::None);
  // Swap with the current active Pokémon, banking it to the source location.
  OwnershipResult activate(uint64_t id, uint8_t source, const RecoveryOptions &options,
                           bool abandonEgg = false);
  // The caller supplies a stable Caught ID and a complete capture-time snapshot.
  // Uses the first available slot, then Collection. No encounter is acknowledged here.
  OwnershipResult storeCapture(const PokemonSnapshot &caught, const RecoveryOptions &options);
  OwnershipResult settleCapture(const PokemonSnapshot &caught, const PokemonSnapshot &rewarded,
                                const RecoveryOptions &options, ItemKey ball = ITEM_NONE);
  // Stage the exact outgoing Pokémon and egg before starting the ceremony.
  OwnershipResult stageEnding(const LifecycleState &egg, Ending ceremony, bool earlyRetire,
                              const RecoveryOptions &options);
  OwnershipResult remove(uint8_t slot, uint64_t id, const RecoveryOptions &options);
  OwnershipResult replay(const RecoveryOptions &options);

  static OwnershipResult inspectStorage();
  static bool matchesActiveCommit(uint32_t generation);
  static OwnerLocation storedLocation(const PokemonSnapshot &snapshot);
  static OwnershipResult readParty(uint8_t slot, PokemonSnapshot &out);
  static OwnershipResult projectParty(PartyMon (&out)[PARTY_SLOTS]);
  static OwnershipResult listCollection(uint32_t offset, uint16_t limit, PokemonSnapshot *out,
                                        uint16_t &count, bool &more, SnapshotOrigin origin = {});

  struct Roster;
  struct Journal;

private:
  static OwnershipResult inspectRoster(Roster &roster, Party::SavedRoster &legacy);
  static OwnershipResult verifyRoster(const Roster &roster, const Party::SavedRoster &legacy);
  OwnershipResult start(OwnershipOperation operation, uint8_t slot, uint64_t id,
                        const LifecycleState *egg, const PokemonSnapshot *caught,
                        Ending ending, const RecoveryOptions &options,
                        const PokemonSnapshot *rewarded = nullptr, bool abandonEgg = false,
                        bool defer = false, ItemKey ball = ITEM_NONE);
  OwnershipResult finish(const Journal &journal, const RecoveryOptions &options);
  SaveAuthority &authority;
  bool suspended = false;
};

namespace OwnershipWire {
constexpr size_t LIFECYCLE_BYTES = 36;
void encodeLifecycle(const LifecycleState &life, uint8_t *bytes);
bool decodeLifecycle(const uint8_t *bytes, LifecycleState &life);
}
#endif
