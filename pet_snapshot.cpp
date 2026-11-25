#include "pet.h"

static_assert(PET_TICK_MS == 60000, "TPC1 v2 measures progress toward a 60-second tick");
static_assert(sizeof(Pet::moves) == sizeof(PokemonSnapshot::moves), "snapshot moveset width");
static_assert(sizeof(Pet::learnQueue) == sizeof(PokemonCareState::learnQueue), "snapshot queue width");
static_assert(sizeof(Pet::nick) == sizeof(PokemonSnapshot::nick), "snapshot nickname width");

SnapshotStatus Pet::captureSnapshot(uint32_t nowMs, PokemonSnapshot &out) const {
  if (frozen) return SnapshotStatus::InvalidArgument;
  return captureCheckpointSnapshot(nowMs, out);
}

SnapshotStatus Pet::captureCheckpointSnapshot(uint32_t nowMs, PokemonSnapshot &out) const {
  uint32_t elapsed = nowMs - lastTick;
  if (isEgg() || starterPick || !liveIdentityValid ||
      ceremony != CER_NONE || endedKind != CER_NONE || retirePending ||
      elapsed >= PET_TICK_MS || learnQCount > sizeof(learnQueue) || goodTicks > UINT8_MAX)
    return SnapshotStatus::InvalidArgument;

  PokemonSnapshot snapshot;
  snapshot.id = liveCollectionId;
  snapshot.origin = (SnapshotOrigin)liveOrigin;
  snapshot.dex = speciesId;
  snapshot.medals = medals;
  snapshot.ivAtk = ivAtk; snapshot.ivDef = ivDef;
  snapshot.ivSpe = ivSpe; snapshot.ivHp = ivHp;
  snapshot.trAtk = trAtk; snapshot.trDef = trDef; snapshot.trSpe = trSpe;
  snapshot.shiny = shiny;
  memcpy(snapshot.nick, nick, sizeof(nick));
  memcpy(snapshot.moves, moves, sizeof(moves));

  auto &care = snapshot.care.emplace();
  care.ageMinutes = ageMinutes;
  care.battleExp = battleExp;
  care.farewellDeclinedAge = farDeclinedAge;
  care.bondAccountingDay = bondAccountingDay.value_or(lastCareDay);
  care.activeTickMs = (uint16_t)elapsed;
  care.fullness = fullness; care.joy = joy; care.energy = energy;
  care.hygiene = hygiene; care.weight = weight; care.poops = poops;
  care.bond = bond; care.berryKnown = berryKnown;
  care.sleeping = sleeping; care.sleepMode = sleepAuto;
  care.careMistakes = careMistakes; care.mistakeCooldown = mistakeCooldown;
  care.neglectTicks = neglectTicks; care.goodTicks = (uint8_t)goodTicks;
  care.bondToday = bondToday;
  care.evoPenalty = evoPen; care.evoDeclinedLv = evoDeclinedLv;
  care.lastLearnLevel = lastLearnLevel;
  care.learnQCount = learnQCount;
  memcpy(care.learnQueue, learnQueue, learnQCount);

  SnapshotStatus status = snapshotValidate(snapshot);
  if (status == SnapshotStatus::Ok) out = snapshot;
  return status;
}

SnapshotStatus Pet::restoreSnapshot(const PokemonSnapshot &snapshot, uint32_t nowMs,
                                    uint32_t nowEpoch) {
  if (prefs.opened || snapshotValidate(snapshot) != SnapshotStatus::Ok)
    return SnapshotStatus::InvalidArgument;

  liveCollectionId = snapshot.id;
  liveOrigin = (uint8_t)snapshot.origin;
  liveIdentityValid = true;
  speciesId = snapshot.dex;
  medals = snapshot.medals;
  ivAtk = snapshot.ivAtk; ivDef = snapshot.ivDef;
  ivSpe = snapshot.ivSpe; ivHp = snapshot.ivHp;
  trAtk = snapshot.trAtk; trDef = snapshot.trDef; trSpe = snapshot.trSpe;
  shiny = snapshot.shiny;
  memcpy(nick, snapshot.nick, sizeof(nick));
  memcpy(moves, snapshot.moves, sizeof(moves));

  const auto &care = *snapshot.care;
  ageMinutes = care.ageMinutes;
  battleExp = care.battleExp;
  farDeclinedAge = care.farewellDeclinedAge;
  bondAccountingDay = care.bondAccountingDay;
  lastTick = nowMs - care.activeTickMs;
  lastSeenEpoch = nowEpoch;
  fullness = care.fullness; joy = care.joy; energy = care.energy;
  hygiene = care.hygiene; weight = care.weight; poops = care.poops;
  bond = care.bond; berryKnown = care.berryKnown;
  sleeping = care.sleeping; sleepAuto = care.sleepMode;
  careMistakes = care.careMistakes; mistakeCooldown = care.mistakeCooldown;
  neglectTicks = care.neglectTicks; goodTicks = care.goodTicks;
  bondToday = care.bondToday;
  evoPen = care.evoPenalty; evoDeclinedLv = care.evoDeclinedLv;
  lastLearnLevel = care.lastLearnLevel;
  learnQCount = care.learnQCount;
  memcpy(learnQueue, care.learnQueue, sizeof(learnQueue));

  frozen = false;
  starterPick = false;
  eggTaps = 0;
  ceremony = endedKind = CER_NONE;
  endedMon = PartyMon{};
  retirePending = false;
  prevSpeciesId = -1;
  newMedal = 0;
  eatUntil = heartUntil = evolveUntil = ceremonyUntil = medalUntil = 0;
  ticksSinceSave = 0;
  pendingSave = false;
  return SnapshotStatus::Ok;
}
