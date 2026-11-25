// Host-only in-memory stand-in for the physical SD collection.
#include "collection.h"
#include "collection_migration.h"
#include <cstring>
#include <vector>

SdCollection collection;
static std::vector<CollectionRecord> g_collection;

CollectionMigrationResult collectionMigrateLegacyBox() { return CollectionMigrationResult(); }
CollectionMigrationStatus collectionCompleteLegacyHandoff() { return MIGRATION_SD_NOT_READY; }
const char *collectionVerifyLegacyBox(const PartyMon (&)[BOX_SLOTS]) { return "box: real SD required"; }

CollectionStatus SdCollection::begin() {
  state = COLLECTION_OK;
  writeProbePassed = true;
  return state;
}
CollectionStatus SdCollection::availability() const { return COLLECTION_OK; }
CollectionStatus SdCollection::read(uint64_t id, CollectionRecord &out) {
  for (const auto &r : g_collection) if (r.id == id) { out = r; return COLLECTION_OK; }
  return COLLECTION_NOT_FOUND;
}
CollectionStatus SdCollection::add(CollectionOrigin origin, const PartyMon &mon,
                                   uint64_t &newId) {
  static uint64_t nextId = 1;
  newId = nextId++;
  bool created = false;
  CollectionStatus s = ensure(newId, origin, mon, created);
  return s;
}
CollectionStatus SdCollection::ensure(uint64_t id, CollectionOrigin origin,
                                      const PartyMon &mon, bool &created) {
  created = false;
  CollectionRecord wanted; wanted.id = id; wanted.origin = origin; wanted.mon = mon;
  uint8_t a[COLLECTION_RECORD_BYTES], b[COLLECTION_RECORD_BYTES];
  if (collectionEncode(wanted, a) != COLLECTION_OK) return COLLECTION_INVALID_ARGUMENT;
  for (const auto &r : g_collection) if (r.id == id) {
    if (collectionEncode(r, b) != COLLECTION_OK || memcmp(a, b, sizeof(a)))
      return COLLECTION_EXISTS;
    return COLLECTION_OK;
  }
  g_collection.push_back(wanted);
  created = true;
  return COLLECTION_OK;
}
CollectionStatus SdCollection::update(uint64_t id, CollectionOrigin origin,
                                      const PartyMon &mon) {
  for (auto &r : g_collection) if (r.id == id) {
    CollectionRecord wanted; wanted.id = id; wanted.origin = origin; wanted.mon = mon;
    uint8_t bytes[COLLECTION_RECORD_BYTES];
    if (collectionEncode(wanted, bytes) != COLLECTION_OK) return COLLECTION_INVALID_ARGUMENT;
    r = wanted; return COLLECTION_OK;
  }
  return COLLECTION_NOT_FOUND;
}
CollectionStatus SdCollection::remove(uint64_t id) {
  for (auto it = g_collection.begin(); it != g_collection.end(); ++it)
    if (it->id == id) { g_collection.erase(it); return COLLECTION_OK; }
  return COLLECTION_NOT_FOUND;
}
CollectionStatus SdCollection::list(uint32_t offset, uint16_t limit,
                                    CollectionRecord *out, uint16_t &count, bool &more,
                                    CollectionOrigin origin) {
  count = 0; more = false;
  if (!out || !limit) return COLLECTION_INVALID_ARGUMENT;
  uint32_t matching = 0;
  for (const auto &r : g_collection) {
    if (origin && r.origin != origin) continue;
    if (matching++ < offset) continue;
    if (count < limit) out[count++] = r;
    else { more = true; break; }
  }
  return COLLECTION_OK;
}
