#pragma once
#include "authority_config.h"
#include <Arduino.h>
#include <Preferences.h>

// The party: pets that finished their life and were kept, rather than being
// dissolved into a single Pokedex bit like every previous ending did.
//
// Only the two endings the player CHOOSES bank a pet -- farewell and release.
// A runaway does not: it is the game's one punishing outcome, and letting a
// neglected pet come back as a team member would take the sting out of it.
#define PARTY_SLOTS 6
// The box: storage beyond the six that fight. Deliberately a SEPARATE NVS key
// rather than a bigger party blob -- growing that blob would change its stride
// and the length-based migration in begin() cannot tell a stride change from a
// slot-count change, so an existing party would be read back misaligned. A new
// key is purely additive and cannot corrupt anything.
#define BOX_SLOTS 18
#define MOVE_SLOTS 4    // the same four every trainer gets in the real games

// A retired pet. Its level is frozen at the moment it joined; it does not keep
// ageing, and nothing about it can be trained any further.
struct PartyMon {
  int16_t dex = 0;      // Pokedex number, 0 = empty slot
  uint16_t level = 1;   // frozen at the moment it was banked
  uint16_t medals = 0;  // what it earned in life
  uint8_t ivAtk = 0, ivDef = 0, ivSpe = 0, ivHp = 0;
  uint8_t trAtk = 0, trDef = 0, trSpe = 0;
  uint8_t shiny = 0;
  char nick[12] = "";
  // Frozen with everything else: the moves you chose while it was alive are
  // what it fights with forever. 0 = empty slot (MOVE_TBL[0] is the "-" filler).
  // Appended at the END of the struct on purpose -- Party::begin() migrates
  // older, shorter blobs by length, and that only works if nothing moved.
  uint8_t moves[MOVE_SLOTS] = { 0, 0, 0, 0 };

  bool empty() const { return dex < 1; }
};

struct PartyIdentity {
  uint64_t id = 0;
  uint64_t fingerprint = 0;
  uint8_t origin = 0; // CollectionOrigin value; kept independent of collection.h
};

uint64_t partyMonFingerprint(const PartyMon &m);

class Party {
public:
  PartyMon slots[PARTY_SLOTS];
  PartyMon box[BOX_SLOTS];

  void begin();                 // load from NVS
  uint8_t count() const;
  bool isFull() const { return count() >= PARTY_SLOTS; }
  int firstFree() const;        // index of the first empty slot, -1 if full
  bool add(const PartyMon &m);  // into the first free slot; false if full
  void replaceAt(uint8_t i, const PartyMon &m);
  bool releaseAt(uint8_t i);    // free a slot again; false if NVS verification fails
  void save();
  uint8_t boxCount() const;
  int boxFirstFree() const;
  bool boxAdd(const PartyMon &m);     // into the first free box slot
  void boxReleaseAt(uint8_t i);
  void boxSave();
  // Migration may inspect the legacy box only after begin() proved that the
  // NVS key was either read completely or legitimately absent.
  bool boxLoadConfirmed() const { return storageReady && boxLoaded; }
  bool partyLoadConfirmed() const { return storageReady && partyLoaded; }
  bool identityLoadConfirmed() const { return storageReady && metadataLoaded && metadataConsistent; }
  bool identityAt(uint8_t i, PartyIdentity &out) const;
  int slotForIdentity(uint64_t id) const;
  enum class SavedOwner : uint8_t { Unknown, Absent, Present };
  struct SavedRoster {
    PartyMon slots[PARTY_SLOTS];
    PartyIdentity identities[PARTY_SLOTS];
  };
  // Returns the invalid key, or nullptr with a verified roster and either an
  // empty Box or a retained Box proven subordinate to a completed SD handoff.
  struct RosterDiagnostic {
    const char *reason = "ok";
    int slot = -1;
    uint64_t storedFingerprint = 0, actualFingerprint = 0;
  };
  static const char *readSavedRoster(SavedRoster &out, RosterDiagnostic *diagnostic = nullptr);
  // Uses only NVS_READONLY handles; never initializes Party or replays storage.
  static void reportSavedRoster();
  bool loadVerifiedRoster();
  // Read only. ID 0 asks whether the persisted party and legacy box are empty.
  static SavedOwner readSavedOwner(uint64_t id, PartyMon &mon, PartyIdentity &identity);
#if TAMAPOKE_AUTHORITY_RECOVERY
  static bool replayBoxIsEmpty();
#endif
  // Used by farewell storage, which stages its own record first.
  bool commitTransferSlot(uint8_t i, const PartyMon &m,
                          const PartyIdentity &identity);
  bool verifyTransferSlot(uint8_t i, const PartyMon &m,
                          const PartyIdentity &identity) const;
  // Swaps a party slot with a box slot. Either may be empty, so this doubles as
  // deposit and withdraw rather than needing three separate operations.
  void swapPartyBox(uint8_t partyIdx, uint8_t boxIdx);

  // combat stats of a party member, same formula as the live pet's
  uint16_t atkOf(const PartyMon &m) const;
  uint16_t defOf(const PartyMon &m) const;
  uint16_t speOf(const PartyMon &m) const;
  uint16_t vitOf(const PartyMon &m) const;
  uint16_t spaOf(const PartyMon &m) const;
  uint16_t spdOf(const PartyMon &m) const;

private:
  friend class TransferCoordinator;
  enum TransferSlotState {
    SLOT_BEFORE, SLOT_METADATA_STALE, SLOT_AFTER, SLOT_UNREADABLE, SLOT_CONFLICT
  };
  TransferSlotState readTransferSlot(uint8_t i, const PartyMon &before,
                                    const PartyIdentity &beforeId, const PartyMon &after,
                                    const PartyIdentity &afterId);
  bool writeTransferSlot(uint8_t i, const PartyMon &after,
                         const PartyIdentity &afterId);
  Preferences prefs;
  bool storageReady = false;
  bool partyLoaded = false;
  bool boxLoaded = false;
  bool metadataLoaded = false;
  bool metadataConsistent = false;
  bool partyBlockedLogged = false;
  bool boxBlockedLogged = false;
  bool metadataBlockedLogged = false;
  PartyIdentity identities[PARTY_SLOTS];
  size_t transferPartyBytes = 0;

  bool savePartyBlob(size_t preserveLength = 0);
  bool saveMetadataBlob();
  bool assignNewIdentity(uint8_t i, uint8_t origin = 1);
};

extern Party party;
