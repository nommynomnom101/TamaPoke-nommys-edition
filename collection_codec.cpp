#include "pokemon_record_wire.h"

using namespace PokemonRecordWire;

static bool validLegacyFields(const CollectionRecord &r) {
  return validProfile(r) && r.mon.level >= 1 && r.mon.level <= 100;
}

CollectionStatus collectionEncode(const CollectionRecord &r,
                                  uint8_t out[COLLECTION_RECORD_BYTES]) {
  if (!validLegacyFields(r)) return COLLECTION_INVALID_ARGUMENT;
  if (!out) return COLLECTION_OK;
  writeHeader(out, COLLECTION_RECORD_VERSION, COLLECTION_RECORD_BYTES);
  writeProfile(r, out);
  put32(out + 12, recordCrc(out, COLLECTION_RECORD_BYTES));
  return COLLECTION_OK;
}

CollectionStatus collectionDecode(const uint8_t *data, size_t length,
                                  CollectionRecord &r) {
  if (!hasPrefix(data, length)) return COLLECTION_CORRUPT;
  if (get16(data + 4) != COLLECTION_RECORD_VERSION)
    return COLLECTION_UNSUPPORTED_VERSION;
  if (!validFrame(data, length, COLLECTION_RECORD_BYTES)) return COLLECTION_CORRUPT;

  CollectionRecord decoded = readProfile(data);
  decoded.mon.nick[sizeof(decoded.mon.nick) - 1] = 0;
  if (!validLegacyFields(decoded)) return COLLECTION_CORRUPT;
  r = decoded;
  return COLLECTION_OK;
}

const char *collectionStatusName(CollectionStatus s) {
  switch (s) {
    case COLLECTION_OK: return "ok";
    case COLLECTION_NOT_MOUNTED: return "not-mounted";
    case COLLECTION_READ_ONLY: return "read-only";
    case COLLECTION_FULL: return "full";
    case COLLECTION_NOT_FOUND: return "not-found";
    case COLLECTION_EXISTS: return "exists";
    case COLLECTION_INVALID_ARGUMENT: return "invalid-argument";
    case COLLECTION_CORRUPT: return "corrupt";
    case COLLECTION_UNSUPPORTED_VERSION: return "unsupported-version";
    case COLLECTION_IO_ERROR: return "io-error";
    case COLLECTION_UNHEALTHY: return "unhealthy";
    default: return "unknown";
  }
}
