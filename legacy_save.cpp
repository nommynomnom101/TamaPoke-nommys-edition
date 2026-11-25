#include "authority_config.h"
#include "legacy_save.h"
#include "pet.h"
#include "i18n.h"
#include "pokemon_record_wire.h"
#include "save.h"
#include <nvs.h>

namespace {
using namespace PokemonRecordWire;
using Status = SaveAuthorityStatus;

class LegacyReader {
public:
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &handle);
  const char *failed = nullptr;
  ~LegacyReader() { if (opened == ESP_OK) nvs_close(handle); }

  bool has(const char *key) {
    const auto err = nvs_find_key(handle, key, nullptr);
    return check(key, err);
  }

  template <typename T, typename Getter>
  bool scalar(const char *key, T &value, Getter get) {
    T next{};
    if (!check(key, get(handle, key, &next))) return false;
    value = next;
    return true;
  }

  bool u8(const char *k, uint8_t &v) { return scalar(k, v, nvs_get_u8); }
  bool u16(const char *k, uint16_t &v) { return scalar(k, v, nvs_get_u16); }
  bool i16(const char *k, int16_t &v) { return scalar(k, v, nvs_get_i16); }
  bool u32(const char *k, uint32_t &v) { return scalar(k, v, nvs_get_u32); }

  bool boolean(const char *k, bool &v) {
    uint8_t n = v;
    if (!u8(k, n)) return false;
    if (n > 1) fail(k);
    v = n != 0;
    return true;
  }

  template <size_t N>
  void string(const char *key, char (&out)[N]) {
    size_t n = N;
    if (check(key, nvs_get_str(handle, key, out, &n)) &&
        (!n || n > N || memchr(out, 0, n) != out + n - 1)) fail(key);
  }

  size_t blob(const char *key, uint8_t *out, size_t capacity, size_t stride = 1) {
    size_t n = capacity;
    if (!check(key, nvs_get_blob(handle, key, out, &n))) return 0;
    if (!n || n > capacity || n % stride) { fail(key); return 0; }
    return n;
  }

  void fail(const char *key) { if (!failed) failed = key; }

private:
  bool check(const char *key, esp_err_t err) {
    if (err == ESP_OK) return true;
    if (err != ESP_ERR_NVS_NOT_FOUND ||
        nvs_find_key(handle, key, nullptr) != ESP_ERR_NVS_NOT_FOUND) fail(key);
    return false;
  }
};

void readPlayer(LegacyReader &in, PlayerState &p) {
  in.string("tnam", p.trainerName);
  in.u8("avtr", p.avatar);
  in.u8("reg", p.region);
  in.u8("lang", p.language);
  in.u8("vol", p.volume);
  in.boolean("snd", p.sound);
  in.u16("badg", p.badges[0]);
  in.u16("badh", p.hardBadges[0]);
  in.blob("dexreg", p.dex, sizeof(p.dex));
  in.blob("dexsh", p.shinyDex, sizeof(p.shinyDex));
  uint8_t easy[2 * (PLAYER_GYM_REGIONS - 1)] = {};
  uint8_t hard[sizeof(easy)] = {};
  in.blob("badgX", easy, sizeof(easy), 2);
  in.blob("badhX", hard, sizeof(hard), 2);
  for (size_t i = 1; i < PLAYER_GYM_REGIONS; ++i) {
    p.badges[i] = get16(easy + 2 * (i - 1));
    p.hardBadges[i] = get16(hard + 2 * (i - 1));
  }
  in.u16("strk", p.streak);
  in.u16("bstrk", p.bestStreak);
  in.u32("cday", p.lastCareDay);
  in.u16("tmedal", p.totalMedals);
  in.u16("mstone", p.lastMilestone);
  in.u16("ghi", p.gameHi);
  in.u16("shi", p.strHi);
  in.u16("qhi", p.spdHi);
  in.u32("wdue", p.wildDueEpoch);
}

constexpr int16_t OLD_DEX[] = {4, 5, 6, 1, 2, 3, 7, 8, 9};

int16_t readSpecies(LegacyReader &in, bool &modern) {
  int16_t species = -1;
  modern = in.i16("dexn", species);
  if (!modern) {
    int8_t old = -1;
    if (!in.scalar("spec", old, nvs_get_i8)) in.fail("spec");
    if (old >= 0 && old < 9) species = OLD_DEX[old];
    else if (old != -1) in.fail("spec");
  }
  if (species < -1 || !species || species > DEX_COUNT) in.fail("dexn");
  return species;
}

void readEgg(LegacyReader &in, bool modern, uint32_t age, uint8_t region, LifecycleState &life) {
  if (modern) {
    if (!in.i16("eggT2", life.eggTarget)) in.fail("eggT2");
  } else {
    int8_t target = -1;
    if (!in.scalar("eggT", target, nvs_get_i8) || target < 0 || target >= 9) in.fail("eggT");
    else life.eggTarget = OLD_DEX[target];
  }
  if (life.eggTarget < 1 || life.eggTarget > DEX_COUNT) in.fail(modern ? "eggT2" : "eggT");
  life.eggRegion = region;
  life.eggAge = static_cast<uint8_t>(age);
  if (age >= 3) in.fail("age");
  in.u8("crack", life.eggTaps);
  in.u8("evop", life.eggEvoPenalty);
  in.u8("bond", life.inheritedBond);
  in.boolean("stpk", life.starterPick);
  in.boolean("eshy", life.eggShiny);
  uint8_t rolls[2 * LIFECYCLE_REGIONS] = {};
  in.blob("eggR", rolls, sizeof(rolls), 2);
  for (size_t i = 0; i < LIFECYCLE_REGIONS; ++i) {
    life.eggByRegion[i] = static_cast<int16_t>(get16(rolls + 2 * i));
    if (life.eggByRegion[i] < 0 || life.eggByRegion[i] > DEX_COUNT) in.fail("eggR");
  }
  if (life.eggTaps >= 3) in.fail("crack");
  if (life.inheritedBond > 100) in.fail("bond");
}

uint8_t legacyIv(LegacyReader &in, const char *key, LegacyIvSource &source) {
  uint8_t gene = 0;
  in.u8(key, gene);
  if (!gene) return 16;  // Old firmware had no recorded IV to preserve.
  source = LegacyIvSource::Genes;
  return 8 + (23 * (min(max((int)gene, 90), 110) - 90)) / 20;
}

void readPokemon(LegacyReader &in, PokemonSnapshot &p, PlayerState &player,
                 LegacyIvSource &source, LegacyProjection projection) {
  auto &c = *p.care;
  c.fullness = c.joy = c.energy = 80;
  c.hygiene = 100;
  in.u8("full", c.fullness);
  in.u8("joy", c.joy);
  in.u8("ene", c.energy);
  in.u8("hyg", c.hygiene);
  in.u8("poop", c.poops);
  in.u8("wgt", c.weight);
  in.u8("bond", c.bond);
  in.u8("mist", c.careMistakes);
  in.u8("evop", c.evoPenalty);
  in.u8("slpa", c.sleepMode);
  in.boolean("sleep", c.sleeping);
  in.boolean("bk", c.berryKnown);
  in.u32("bexp", c.battleExp);
  c.bondAccountingDay = player.lastCareDay;
  in.u16("medal", p.medals);
  in.boolean("shy", p.shiny);
  in.string("nick", p.nick);
  if (in.u8("ivat", p.ivAtk)) {
    source = LegacyIvSource::IndividualValues;
    if (!in.u8("ivdf", p.ivDef)) in.fail("ivdf");
    if (!in.u8("ivsp", p.ivSpe)) in.fail("ivsp");
    if (!in.u8("ivhp", p.ivHp)) in.fail("ivhp");
  } else {
    if (in.has("ivdf") || in.has("ivsp") || in.has("ivhp")) in.fail("ivat");
    p.ivAtk = legacyIv(in, "gatk", source);
    p.ivDef = legacyIv(in, "gdef", source);
    p.ivSpe = legacyIv(in, "gspe", source);
    p.ivHp = 16;
  }
  in.u8("tatk", p.trAtk);
  in.u8("tdef", p.trDef);
  in.u8("tspe", p.trSpe);
  if (projection == LegacyProjection::Current) {
    if (p.trAtk > 100 || p.trDef > 100 || p.trSpe > 100) in.fail("training");
    p.trAtk = min(p.trAtk, Pet::trMaxFor(p.ivAtk));
    p.trDef = min(p.trDef, Pet::trMaxFor(p.ivDef));
    p.trSpe = min(p.trSpe, Pet::trMaxFor(p.ivSpe));
  }
  const size_t movesBytes = in.blob("mvs", p.moves, sizeof(p.moves));
  if (movesBytes && movesBytes != sizeof(p.moves)) in.fail("mvs");
  in.u8("mvlv", c.lastLearnLevel);
  for (uint8_t move : p.moves) if (move >= MOVE_COUNT) in.fail("mvs");
  if (in.failed) return;

  // Use the same fallback and gate checks as Pet::load on a detached object.
  Pet detached;
  detached.speciesId = p.dex;
  detached.ageMinutes = c.ageMinutes;
  detached.battleExp = c.battleExp;
  detached.lastLearnLevel = c.lastLearnLevel;
  memcpy(detached.moves, p.moves, sizeof(p.moves));
  if (!detached.moveCount() && !detached.lastLearnLevel) {
    detached.relearnFromLevel();
    detached.lastLearnLevel = detached.level();
  }
  detached.checkLearnGates();
  memcpy(p.moves, detached.moves, sizeof(p.moves));
  c.lastLearnLevel = detached.lastLearnLevel;
  c.learnQCount = detached.learnQCount;
  memcpy(c.learnQueue, detached.learnQueue, detached.learnQCount);
  const size_t byte = (p.dex - 1) / 8;
  const uint8_t bit = 1 << ((p.dex - 1) % 8);
  player.dex[byte] |= bit;
  if (p.shiny) player.shinyDex[byte] |= bit;
}
}

SaveAuthorityStatus readLegacySave(SaveState &out, const char *&key, LegacyIvSource *ivSource,
                                   LegacyProjection projection) {
  key = nullptr;
  if (ivSource) *ivSource = LegacyIvSource::NoneRecorded;
  LegacyReader in;
  if (in.opened == ESP_ERR_NVS_NOT_FOUND) return Status::NewDevice;
  if (in.opened != ESP_OK) { key = "tamapoke"; return Status::LegacyInvalid; }

  bool initialized = false;
  if (!in.boolean("init", initialized) || !initialized) {
    if (in.has("init")) in.fail("init");
    for (size_t i = 0; i < SAVE_FIELD_COUNT && !in.failed; ++i) {
      const char *field = SAVE_FIELDS[i].key;
      // Settings can be saved before an active game exists. Other known keys
      // without init are evidence of an interrupted or incomplete legacy save.
      if (!strncmp(field, "pkcp_", 5) || !strncmp(field, "plcp_", 5) || !strncmp(field, "svcp_", 5))
        continue;
      if (strcmp(field, "lang") && strcmp(field, "snd") && strcmp(field, "vol") && in.has(field))
        in.fail(field);
    }
    PlayerState settings;
    if (in.u8("lang", settings.language) && settings.language >= LANG_COUNT) in.fail("lang");
    if (in.u8("vol", settings.volume) && settings.volume > 10) in.fail("vol");
    in.boolean("snd", settings.sound);
    key = in.failed;
    return key ? Status::LegacyInvalid : Status::NewDevice;
  }

  SaveState state;
  LegacyIvSource source = LegacyIvSource::NoneRecorded;
  readPlayer(in, state.player);
  auto &life = state.lifecycle;
  in.u32("seen", life.seenEpoch);
  // Scalars have no shared commit with the age sample. Keep the recorded
  // value for diagnosis and require an explicit RTC rebase before catch-up.
  life.anchorUncertain = projection == LegacyProjection::Current;
  in.boolean("froz", life.frozen);
  in.boolean("rtpn", life.retirePending);
  uint8_t ending = 0;
  in.u8("lend", ending);
  if (ending > 3) in.fail("lend");
  life.lastEnd = static_cast<Ending>(ending);
  // rtpn is durable, but legacy did not persist the ceremony start. Let
  // recovery block this ambiguous boundary instead of finishing an ending.
  if (life.retirePending) in.fail("rtpn");

  bool modern = false;
  const int16_t species = readSpecies(in, modern);
  uint32_t age = 0;
  if (!in.u32("age", age)) in.fail("age");
  uint8_t legacyId[8] = {};
  uint8_t origin = 1;
  const size_t idLength = in.blob("liveid", legacyId, sizeof(legacyId));
  const bool hasOrigin = in.u8("liveorg", origin);
  const uint64_t id = get64(legacyId);
  if ((idLength && idLength != sizeof(legacyId)) || (idLength != 0) != hasOrigin)
    in.fail("liveid");
  if ((origin != 1 && origin != 2) || (!id && origin == 2)) in.fail("liveorg");

  if (species == -1) {
    if (id || life.frozen) in.fail(id ? "liveid" : "froz");
    readEgg(in, modern, age, state.player.region, life);
  } else if (!in.failed) {
    life.kind = ActiveKind::Pokemon;
    auto &p = state.pokemon.emplace();
    p.id = id ? id : 1;  // Validate the projection with a placeholder.
    p.origin = static_cast<SnapshotOrigin>(origin);
    p.dex = species;
    p.care.emplace().ageMinutes = age;
    bool starter = false;
    if (in.boolean("stpk", starter) && starter) in.fail("stpk");
    readPokemon(in, p, state.player, source, projection);
    if (snapshotValidate(p) != SnapshotStatus::Ok) in.fail("pokemon");
    p.id = id;
  }
  uint8_t encoded[PLAYER_PAYLOAD_BYTES];
  if (!CheckpointWire::encodePlayer(state.player, encoded)) in.fail("player");
  key = in.failed;
  if (key) return Status::LegacyInvalid;
  if (ivSource) *ivSource = source;
  out = state;
  return Status::Legacy;
}
