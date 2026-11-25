#pragma once
#include "save_authority.h"

class Pet;

enum class BootDisposition : uint8_t { Blocked, RecoveryRequired, PreviewReady };
enum class LegacyEligibility : uint8_t { Blocked, NewDevice, Egg, PokemonWithId, PokemonNeedsId };
enum class BootInventory : uint8_t { Verified, SdUnavailable, SdUnreadable, SdRecovery, PartyUnverified, Duplicate };
enum class BootClock : uint8_t { NotChecked, Unavailable, BeforeAnchor, Verified };

struct BootResult {
  SaveAuthorityResult authority;
  BootDisposition disposition = BootDisposition::Blocked;
  LegacyEligibility legacy = LegacyEligibility::Blocked;
  BootInventory inventory = BootInventory::SdUnavailable;
  CollectionStatus sd = COLLECTION_NOT_MOUNTED;
  BootClock clock = BootClock::NotChecked;
  OfflinePlan offline;
  const char *partyKey = nullptr;
  Ending ending = Ending::None;
  uint64_t duplicate = 0;
  bool damagedPeer = false;
  bool hydrationFailed = false;

  // C1 only installs a read-only preview. No disposition grants writes.
  const char *diagnostic() const;
};

// SD has been mounted, if available, without legacy initialization. This
// entry point runs before any gameplay or storage writers start.
BootResult bootWithAuthority(Pet &pet, uint32_t (*readMillis)(), uint32_t (*readRtc)());

// Maps checkpoint state bidirectionally. Installing a detached candidate
// leaves settings and scheduler globals alone until the commit verifies.
struct BootStateHydration {
  static bool install(Pet &pet, const SaveState &state, uint32_t nowMs);
  static void installSettings(const PlayerState &state);
  static bool capture(const Pet &pet, SaveState &state, uint32_t nowMs);
};

#if TAMAPOKE_AUTHORITY_BOOT && defined(ARDUINO_ARCH_ESP32)
void requireBootNvsWriteGuard();
#if TAMAPOKE_AUTHORITY_GAMEPLAY
bool armHybridNvs();
void reportHybridMemory();
#endif
#endif
