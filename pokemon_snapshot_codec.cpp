#include "pokemon_snapshot.h"
#include "pokemon_record_wire.h"

using namespace PokemonRecordWire;

static_assert(sizeof(PokemonSnapshot::nick) == sizeof(PartyMon::nick), "TPC1 nickname width");
static_assert(sizeof(PokemonSnapshot::moves) == MOVE_SLOTS, "TPC1 moveset width");
static_assert((uint8_t)SnapshotOrigin::Raised == COLLECTION_RAISED &&
              (uint8_t)SnapshotOrigin::Caught == COLLECTION_CAUGHT, "TPC1 origin values");

namespace {
constexpr uint8_t BERRY_KNOWN = 1 << 0;
constexpr uint8_t SLEEPING = 1 << 1;
constexpr uint8_t CARE_FLAGS = BERRY_KNOWN | SLEEPING;
constexpr uint32_t V2_MAX_BATTLE_EXP = 5940;
constexpr uint16_t V2_TICK_MS = 60000;

CollectionRecord profileOf(const PokemonSnapshot &s) {
  CollectionRecord r;
  r.id = s.id;
  r.origin = (CollectionOrigin)s.origin;
  r.mon.dex = s.dex;
  r.mon.level = s.legacyLevel;
  r.mon.medals = s.medals;
  r.mon.ivAtk = s.ivAtk; r.mon.ivDef = s.ivDef;
  r.mon.ivSpe = s.ivSpe; r.mon.ivHp = s.ivHp;
  r.mon.trAtk = s.trAtk; r.mon.trDef = s.trDef; r.mon.trSpe = s.trSpe;
  r.mon.shiny = s.shiny;
  memcpy(r.mon.nick, s.nick, sizeof(s.nick));
  memcpy(r.mon.moves, s.moves, sizeof(s.moves));
  return r;
}

PokemonSnapshot snapshotOf(const CollectionRecord &r) {
  PokemonSnapshot s;
  s.id = r.id;
  s.origin = (SnapshotOrigin)r.origin;
  s.dex = r.mon.dex;
  s.legacyLevel = r.mon.level;
  s.medals = r.mon.medals;
  s.ivAtk = r.mon.ivAtk; s.ivDef = r.mon.ivDef;
  s.ivSpe = r.mon.ivSpe; s.ivHp = r.mon.ivHp;
  s.trAtk = r.mon.trAtk; s.trDef = r.mon.trDef; s.trSpe = r.mon.trSpe;
  s.shiny = r.mon.shiny != 0;
  memcpy(s.nick, r.mon.nick, sizeof(s.nick));
  memcpy(s.moves, r.mon.moves, sizeof(s.moves));
  return s;
}

bool validCare(const PokemonCareState &c) {
  // These are v2 wire bounds. Bond awards can cross the daily limit in one grant.
  if (c.battleExp > V2_MAX_BATTLE_EXP || c.activeTickMs >= V2_TICK_MS ||
      c.fullness > 100 || c.joy > 100 || c.energy > 100 || c.hygiene > 100 ||
      c.weight > 100 || c.poops > 3 || c.bond > 100 || c.bondToday > 24 ||
      c.sleepMode > 2 || c.mistakeCooldown > 60 ||
      c.neglectTicks > 60 || c.goodTicks > 59 ||
      c.evoDeclinedLv > 100 || c.lastLearnLevel > 100 ||
      c.learnQCount > sizeof(c.learnQueue))
    return false;
  for (uint8_t i = 0; i < sizeof(c.learnQueue); i++) {
    uint8_t move = c.learnQueue[i];
    if (i < c.learnQCount ? (move == 0 || move >= MOVE_COUNT) : move != 0)
      return false;
  }
  return true;
}

void writeCare(const PokemonCareState &c, uint8_t *out) {
  put32(out + 58, c.ageMinutes);
  put32(out + 62, c.battleExp);
  put32(out + 66, c.farewellDeclinedAge);
  put16(out + 70, c.activeTickMs);
  out[72] = c.fullness; out[73] = c.joy; out[74] = c.energy;
  out[75] = c.hygiene; out[76] = c.weight; out[77] = c.poops; out[78] = c.bond;
  out[79] = (c.berryKnown ? BERRY_KNOWN : 0) | (c.sleeping ? SLEEPING : 0);
  out[80] = c.careMistakes; out[81] = c.mistakeCooldown;
  out[82] = c.neglectTicks; out[83] = c.goodTicks; out[84] = c.bondToday;
  out[85] = c.sleepMode; out[86] = c.evoPenalty; out[87] = c.evoDeclinedLv;
  out[88] = c.lastLearnLevel; out[89] = c.learnQCount;
  memcpy(out + 90, c.learnQueue, sizeof(c.learnQueue));
  put32(out + 98, c.bondAccountingDay);
}

PokemonCareState readCare(const uint8_t *data) {
  PokemonCareState c;
  c.ageMinutes = get32(data + 58);
  c.battleExp = get32(data + 62);
  c.farewellDeclinedAge = get32(data + 66);
  c.activeTickMs = get16(data + 70);
  c.fullness = data[72]; c.joy = data[73]; c.energy = data[74];
  c.hygiene = data[75]; c.weight = data[76]; c.poops = data[77]; c.bond = data[78];
  c.berryKnown = (data[79] & BERRY_KNOWN) != 0;
  c.sleeping = (data[79] & SLEEPING) != 0;
  c.careMistakes = data[80]; c.mistakeCooldown = data[81];
  c.neglectTicks = data[82]; c.goodTicks = data[83]; c.bondToday = data[84];
  c.sleepMode = data[85]; c.evoPenalty = data[86]; c.evoDeclinedLv = data[87];
  c.lastLearnLevel = data[88]; c.learnQCount = data[89];
  memcpy(c.learnQueue, data + 90, sizeof(c.learnQueue));
  c.bondAccountingDay = get32(data + 98);
  return c;
}
}  // namespace

SnapshotStatus snapshotValidate(const PokemonSnapshot &s) {
  if (!s.care || s.legacyLevel != 0 ||
      s.nick[sizeof(s.nick) - 1] != 0 || !validCare(*s.care))
    return SnapshotStatus::InvalidArgument;
  return validProfile(profileOf(s)) ? SnapshotStatus::Ok : SnapshotStatus::InvalidArgument;
}

SnapshotStatus snapshotEncode(const PokemonSnapshot &s, uint8_t *out, size_t capacity) {
  if (!out || capacity < POKEMON_SNAPSHOT_BYTES || snapshotValidate(s) != SnapshotStatus::Ok)
    return SnapshotStatus::InvalidArgument;
  CollectionRecord profile = profileOf(s);

  writeHeader(out, POKEMON_SNAPSHOT_VERSION, POKEMON_SNAPSHOT_BYTES);
  writeProfile(profile, out);
  writeCare(*s.care, out);
  put32(out + 12, recordCrc(out, POKEMON_SNAPSHOT_BYTES));
  return SnapshotStatus::Ok;
}

SnapshotStatus PokemonRecordWire::snapshotHeader(const uint8_t *data, size_t length,
                                                uint16_t &version, size_t &recordBytes) {
  version = 0;
  recordBytes = 0;
  if (!data || length < VERSION_PREFIX_BYTES || memcmp(data, MAGIC, 4) != 0)
    return SnapshotStatus::Corrupt;
  version = get16(data + 4);
  if (version == COLLECTION_RECORD_VERSION) recordBytes = COLLECTION_RECORD_BYTES;
  else if (version == POKEMON_SNAPSHOT_VERSION) recordBytes = POKEMON_SNAPSHOT_BYTES;
  else return SnapshotStatus::UnsupportedVersion;
  if (length < HEADER_BYTES || get16(data + 6) != HEADER_BYTES ||
      get32(data + 8) != recordBytes)
    return SnapshotStatus::Corrupt;
  return SnapshotStatus::Ok;
}

SnapshotStatus snapshotDecode(const uint8_t *data, size_t length, PokemonSnapshot &out) {
  uint16_t version;
  size_t expected;
  SnapshotStatus header = snapshotHeader(data, length, version, expected);
  if (header != SnapshotStatus::Ok) return header;
  if (length != expected) return SnapshotStatus::Corrupt;
  if (version == COLLECTION_RECORD_VERSION) {
    CollectionRecord legacy;
    if (collectionDecode(data, length, legacy) != COLLECTION_OK)
      return SnapshotStatus::Corrupt;
    out = snapshotOf(legacy);
    return SnapshotStatus::Ok;
  }
  if (!validFrame(data, length, POKEMON_SNAPSHOT_BYTES) ||
      data[25] || data[26] || data[27] || data[53] || (data[79] & ~CARE_FLAGS))
    return SnapshotStatus::Corrupt;
  CollectionRecord profile = readProfile(data);
  PokemonCareState care = readCare(data);
  if (!validProfile(profile) || profile.mon.level != 0 || !validCare(care))
    return SnapshotStatus::Corrupt;

  PokemonSnapshot decoded = snapshotOf(profile);
  decoded.care = care;
  out = decoded;
  return SnapshotStatus::Ok;
}
