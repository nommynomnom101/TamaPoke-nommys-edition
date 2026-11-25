#pragma once
#include "collection.h"
#include "dex.h"
#include "moves.h"
#include "pokemon_snapshot.h"
#include <string.h>

// Internal TPC1 framing and common profile payload. V1 and v2 differ in
// their version, total length, and the meaning of the word at offset 30.
namespace PokemonRecordWire {
constexpr char MAGIC[] = "TPC1";
constexpr uint16_t VERSION_PREFIX_BYTES = 6;
constexpr uint16_t HEADER_BYTES = 16;

// Identifies a TPC1 version from its prefix, even when the remainder is torn.
// A known frame must have the expected header and declared record lengths.
SnapshotStatus snapshotHeader(const uint8_t *data, size_t length,
                              uint16_t &version, size_t &recordBytes);

inline void put16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
inline void put32(uint8_t *p, uint32_t v) {
  for (uint8_t i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
inline void put64(uint8_t *p, uint64_t v) {
  for (uint8_t i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
inline uint16_t get16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
inline uint32_t get32(const uint8_t *p) {
  uint32_t v = 0;
  for (uint8_t i = 0; i < 4; i++) v |= (uint32_t)p[i] << (8 * i);
  return v;
}
inline uint64_t get64(const uint8_t *p) {
  uint64_t v = 0;
  for (uint8_t i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
  return v;
}

inline uint32_t recordCrc(const uint8_t *data, size_t length) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < length; i++) {
    // The checksum field contributes four zero bytes in both directions.
    if (i < 12 || i >= HEADER_BYTES) crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
  }
  return ~crc;
}

inline bool hasPrefix(const uint8_t *data, size_t length) {
  return data && length >= 12 && memcmp(data, MAGIC, 4) == 0;
}

inline bool validFrame(const uint8_t *data, size_t length, size_t expected) {
  return length == expected && get16(data + 6) == HEADER_BYTES &&
         get32(data + 8) == expected && get32(data + 12) == recordCrc(data, length);
}

inline void writeHeader(uint8_t *out, uint16_t version, uint32_t length) {
  memset(out, 0, length);
  memcpy(out, MAGIC, 4);
  put16(out + 4, version);
  put16(out + 6, HEADER_BYTES);
  put32(out + 8, length);
}

inline bool validProfile(const CollectionRecord &r) {
  if (!r.id || (r.origin != COLLECTION_RAISED && r.origin != COLLECTION_CAUGHT) ||
      r.mon.dex < 1 || r.mon.dex > DEX_COUNT ||
      r.mon.ivAtk > 31 || r.mon.ivDef > 31 || r.mon.ivSpe > 31 || r.mon.ivHp > 31 ||
      r.mon.trAtk > 100 || r.mon.trDef > 100 || r.mon.trSpe > 100 ||
      r.mon.shiny > 1)
    return false;
  for (uint8_t move : r.mon.moves)
    if (move >= MOVE_COUNT) return false;
  return true;
}

inline void writeProfile(const CollectionRecord &r, uint8_t *out) {
  put64(out + 16, r.id);
  out[24] = (uint8_t)r.origin;
  put16(out + 28, (uint16_t)r.mon.dex);
  put16(out + 30, r.mon.level);
  put16(out + 32, r.mon.medals);
  out[34] = r.mon.ivAtk; out[35] = r.mon.ivDef;
  out[36] = r.mon.ivSpe; out[37] = r.mon.ivHp;
  out[38] = r.mon.trAtk; out[39] = r.mon.trDef; out[40] = r.mon.trSpe;
  out[41] = r.mon.shiny;
  memcpy(out + 42, r.mon.nick, sizeof(r.mon.nick));
  memcpy(out + 54, r.mon.moves, MOVE_SLOTS);
}

inline CollectionRecord readProfile(const uint8_t *data) {
  CollectionRecord r;
  r.id = get64(data + 16);
  r.origin = (CollectionOrigin)data[24];
  r.mon.dex = (int16_t)get16(data + 28);
  r.mon.level = get16(data + 30);
  r.mon.medals = get16(data + 32);
  r.mon.ivAtk = data[34]; r.mon.ivDef = data[35];
  r.mon.ivSpe = data[36]; r.mon.ivHp = data[37];
  r.mon.trAtk = data[38]; r.mon.trDef = data[39]; r.mon.trSpe = data[40];
  r.mon.shiny = data[41];
  memcpy(r.mon.nick, data + 42, sizeof(r.mon.nick));
  memcpy(r.mon.moves, data + 54, MOVE_SLOTS);
  return r;
}
}  // namespace PokemonRecordWire
