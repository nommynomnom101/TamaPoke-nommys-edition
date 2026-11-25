#include "collection_migration.h"

static void hashByte(uint64_t &h, uint8_t v) {
  h ^= v;
  h *= 1099511628211ULL;
}
static void hash16(uint64_t &h, uint16_t v) {
  hashByte(h, (uint8_t)v); hashByte(h, (uint8_t)(v >> 8));
}

uint64_t collectionLegacyFingerprint(const PartyMon &m) {
  uint64_t h = 1469598103934665603ULL;
  const char tag[] = "TamaPoke-NVS-box-v1";
  for (size_t i = 0; i < sizeof(tag) - 1; i++) hashByte(h, (uint8_t)tag[i]);
  hash16(h, (uint16_t)m.dex); hash16(h, m.level); hash16(h, m.medals);
  hashByte(h, m.ivAtk); hashByte(h, m.ivDef); hashByte(h, m.ivSpe); hashByte(h, m.ivHp);
  hashByte(h, m.trAtk); hashByte(h, m.trDef); hashByte(h, m.trSpe); hashByte(h, m.shiny);
  for (size_t i = 0; i < sizeof(m.nick); i++) hashByte(h, (uint8_t)m.nick[i]);
  for (uint8_t i = 0; i < MOVE_SLOTS; i++) hashByte(h, m.moves[i]);
  return h ? h : 1;
}

uint64_t collectionLegacyId(uint8_t slot, uint64_t fingerprint) {
  uint64_t h = 1469598103934665603ULL;
  const char tag[] = "TamaPoke-migrated-box-id-v1";
  for (size_t i = 0; i < sizeof(tag) - 1; i++) hashByte(h, (uint8_t)tag[i]);
  hashByte(h, slot);
  for (uint8_t i = 0; i < 8; i++) hashByte(h, (uint8_t)(fingerprint >> (8 * i)));
  return h ? h : 1;
}
