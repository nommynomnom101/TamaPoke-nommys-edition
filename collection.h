#pragma once
#include <Arduino.h>
#include "party.h"
#include "pokemon_snapshot.h"

// Expandable SD record store. Ownership-aware callers use OwnershipTransactions
// to distinguish complete PARTY records from logical Collection records.
enum CollectionOrigin : uint8_t {
  COLLECTION_RAISED = 1,
  COLLECTION_CAUGHT = 2,
};

enum CollectionStatus : uint8_t {
  COLLECTION_OK = 0,
  COLLECTION_NOT_MOUNTED,
  COLLECTION_READ_ONLY,
  COLLECTION_FULL,
  COLLECTION_NOT_FOUND,
  COLLECTION_EXISTS,
  COLLECTION_INVALID_ARGUMENT,
  COLLECTION_CORRUPT,
  COLLECTION_UNSUPPORTED_VERSION,
  COLLECTION_IO_ERROR,
  COLLECTION_UNHEALTHY,
};

struct CollectionRecord {
  uint64_t id = 0;
  CollectionOrigin origin = COLLECTION_RAISED;
  PartyMon mon;
};

// Fixed, explicitly encoded record size. No compiler struct layout is written.
#define COLLECTION_RECORD_VERSION 1
#define COLLECTION_RECORD_BYTES 58

CollectionStatus collectionEncode(const CollectionRecord &record,
                                  uint8_t out[COLLECTION_RECORD_BYTES]);
CollectionStatus collectionDecode(const uint8_t *data, size_t length,
                                  CollectionRecord &record);
const char *collectionStatusName(CollectionStatus status);

class SdCollection {
public:
  CollectionStatus begin();
  CollectionStatus inspectBootStorage();
  // Only called after durable, explicit fresh-start authorization.
  bool eraseGameData();
  CollectionStatus status() const { return state; }
  CollectionStatus availability() const;

  CollectionStatus read(uint64_t id, CollectionRecord &out);
  CollectionStatus readSnapshot(uint64_t id, PokemonSnapshot &out);
  CollectionStatus add(CollectionOrigin origin, const PartyMon &mon,
                       uint64_t &newId);
  // Idempotent import for migrations: creates this exact ID, or succeeds only
  // when the existing validated record has identical encoded contents.
  CollectionStatus ensure(uint64_t id, CollectionOrigin origin,
                          const PartyMon &mon, bool &created);
  CollectionStatus update(uint64_t id, CollectionOrigin origin,
                          const PartyMon &mon);
  CollectionStatus remove(uint64_t id);

  // Directory-order pagination. `more` means another matching record exists.
  // The legacy view includes only v1. The snapshot view includes both versions.
  // A scan can return an error after filling part of the page.
  CollectionStatus list(uint32_t offset, uint16_t limit,
                        CollectionRecord *out, uint16_t &count, bool &more,
                        CollectionOrigin origin = (CollectionOrigin)0);
  CollectionStatus listSnapshots(uint32_t offset, uint16_t limit,
                                 PokemonSnapshot *out, uint16_t &count, bool &more,
                                 SnapshotOrigin origin = (SnapshotOrigin)0);

#if TAMAPOKE_AUTHORITY_RECOVERY
  struct Inventory {
    uint32_t count = 0;
    uint64_t sum = 0, parity = 0;
    bool operator==(const Inventory &other) const {
      return count == other.count && sum == other.sum && parity == other.parity;
    }
    void include(const uint8_t *bytes, size_t length, bool add = true);
  };

  // These methods require a serialized and externally paired host fixture.
  // Inspect all files before allowing any protocol-specific mutation.
  CollectionStatus inspectReplayStorage(uint64_t outgoing, uint64_t incoming, bool handover = false);
  CollectionStatus replayTransferFiles(const CollectionRecord *outgoing,
                                      const CollectionRecord *incoming,
                                      bool mayCreateOutgoing, bool mayHaveRemovedIncoming);
  CollectionStatus replayHandoverFile(const PokemonSnapshot &snapshot);
  CollectionStatus replayLooseArtifacts(uint64_t protectedId);
#endif

private:
#if TAMAPOKE_AUTHORITY_RECOVERY
  friend class OwnershipTransactions;
  // Called under a verified ownership journal, with a checkpoint or the journal
  // retaining exact bytes if the filesystem loses a candidate.
  CollectionStatus snapshotInventory(Inventory &out, uint64_t first = 0, uint64_t second = 0);
  CollectionStatus inspectSnapshotFiles(const PokemonSnapshot &snapshot, uint8_t &files);
  CollectionStatus ensureSnapshot(const PokemonSnapshot &snapshot);
  CollectionStatus removeSnapshot(const PokemonSnapshot &snapshot);
#endif
  CollectionStatus state = COLLECTION_NOT_MOUNTED;
  bool writeProbePassed = false;
  bool directoryMissing = false;

  CollectionStatus requireRead() const;
  CollectionStatus requireWrite() const;
  CollectionStatus listRecords(uint32_t offset, uint16_t limit, CollectionRecord *legacy,
                               PokemonSnapshot *snapshots, uint16_t &count, bool &more,
                               uint8_t origin, const uint64_t *excluded = nullptr);
  CollectionStatus writeCandidate(const char *path,
                                  const CollectionRecord &record);
  CollectionStatus writeCandidateBytes(const char *path, const uint8_t *bytes, size_t size);
  CollectionStatus inspectStorage(uint64_t outgoing, uint64_t incoming, bool handover,
                                  bool allowLoose
#if TAMAPOKE_AUTHORITY_RECOVERY
                                  , Inventory *inventory = nullptr
#endif
                                  );
  CollectionStatus recover();
  CollectionStatus recoverId(uint64_t id, bool apply = true);
  CollectionStatus writeFailureStatus() const;
};

extern SdCollection collection;
