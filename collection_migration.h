#pragma once
#include <Arduino.h>
#include "collection.h"

enum CollectionMigrationStatus : uint8_t {
  MIGRATION_OK = 0,
  MIGRATION_NVS_NOT_READY,
  MIGRATION_SD_NOT_READY,
  MIGRATION_SOURCE_CHANGED,
  MIGRATION_METADATA_CORRUPT,
  MIGRATION_UNSUPPORTED_VERSION,
  MIGRATION_RECORD_MISMATCH,
  MIGRATION_IO_ERROR,
};

struct CollectionMigrationResult {
  CollectionMigrationStatus status = MIGRATION_OK;
  uint8_t migrated = 0;
  uint8_t alreadyPresent = 0;
  int8_t failedSlot = -1;
};

// Pure helpers are public so the host suite can pin deterministic idempotency.
uint64_t collectionLegacyFingerprint(const PartyMon &mon);
uint64_t collectionLegacyId(uint8_t slot, uint64_t fingerprint);

// Boot-time, additive copy only. Never writes Party or its NVS namespace.
CollectionMigrationResult collectionMigrateLegacyBox();

// Legacy boot may complete this one-way handoff after a confirmed empty box.
// It leaves the NVS box and historical migration markers intact.
CollectionMigrationStatus collectionCompleteLegacyHandoff();

// Validate one observed migration entry without replaying or deleting it.
CollectionStatus collectionInspectMigrationEntry(const char *name);

// Read-only eligibility proof for a retained Box. Requires a completed handoff;
// missing post-handoff records are never recreated. Returns a diagnostic key.
const char *collectionVerifyLegacyBox(const PartyMon (&box)[BOX_SLOTS]);
