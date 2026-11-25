#include "pokemon_snapshot.h"
#include "pokemon_record_wire.h"
#include "pet.h"
#include <array>
#include <cstdio>

uint32_t g_seed = 71;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
static uint32_t nowMs = 0;
uint32_t millis() { return nowMs; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}

static int failures = 0;

static void check(bool ok, const char *message) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", message);
  if (!ok) failures++;
}

// The Phase 0B collection_test SPARK fixture in its frozen wire representation.
static constexpr uint8_t V1[] = {
  0x54, 0x50, 0x43, 0x31, 0x01, 0x00, 0x10, 0x00, 0x3A, 0x00, 0x00, 0x00,
  0x73, 0x52, 0xA7, 0xBF, 0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01,
  0x02, 0x00, 0x00, 0x00, 0x85, 0x00, 0x49, 0x00, 0xC8, 0x01, 0x1F, 0x16,
  0x11, 0x09, 0x58, 0x4D, 0x42, 0x01, 0x53, 0x50, 0x41, 0x52, 0x4B, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x44,
};

static constexpr uint8_t V2[] = {
  0x54, 0x50, 0x43, 0x31, 0x02, 0x00, 0x10, 0x00, 0x66, 0x00, 0x00, 0x00,
  0xCE, 0xCE, 0x04, 0xE6, 0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01,
  0x02, 0x00, 0x00, 0x00, 0x85, 0x00, 0x00, 0x00, 0xC8, 0x01, 0x1F, 0x16,
  0x11, 0x09, 0x58, 0x4D, 0x42, 0x01, 0x53, 0x50, 0x41, 0x52, 0x4B, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x44, 0xEB, 0x04,
  0x00, 0x00, 0x3E, 0x00, 0x00, 0x00, 0x44, 0x16, 0x00, 0x00, 0xEE, 0xE7,
  0x3F, 0x29, 0x61, 0x19, 0x25, 0x02, 0x54, 0x03, 0x11, 0x3B, 0x06, 0x3A,
  0x18, 0x02, 0x18, 0x13, 0x16, 0x03, 0x05, 0x07, 0x09, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x8A, 0x51, 0x00, 0x00,
};

static_assert(sizeof(V1) == COLLECTION_RECORD_BYTES, "legacy fixture size");
static_assert(sizeof(V2) == POKEMON_SNAPSHOT_BYTES, "snapshot fixture size");
using Bytes = std::array<uint8_t, POKEMON_SNAPSHOT_BYTES>;

static PokemonSnapshot sample() {
  PokemonSnapshot s;
  s.id = 0x0123456789ABCDEFULL;
  s.origin = SnapshotOrigin::Caught;
  s.dex = 133;
  s.medals = 456;
  s.ivAtk = 31; s.ivDef = 22; s.ivSpe = 17; s.ivHp = 9;
  s.trAtk = 88; s.trDef = 77; s.trSpe = 66;
  s.shiny = true;
  memcpy(s.nick, "SPARK", sizeof("SPARK"));
  s.moves[0] = MV_TACKLE; s.moves[1] = MV_DOUBLE_EDGE;
  s.moves[2] = MV_SWIFT; s.moves[3] = MV_BITE;
  auto &c = s.care.emplace();
  c.ageMinutes = 1259; c.battleExp = 62; c.farewellDeclinedAge = 5700;
  c.activeTickMs = 59374;
  c.fullness = 63; c.joy = 41; c.energy = 97; c.hygiene = 25; c.weight = 37;
  c.poops = 2; c.bond = 84; c.berryKnown = true; c.sleeping = true;
  c.careMistakes = 17; c.mistakeCooldown = 59; c.neglectTicks = 6;
  c.goodTicks = 58; c.bondToday = 24; c.bondAccountingDay = 20874;
  c.sleepMode = SLEEP_PLAYER; c.evoPenalty = 24; c.evoDeclinedLv = 19;
  c.lastLearnLevel = 22; c.learnQCount = 3;
  c.learnQueue[0] = MV_QUICK_ATTACK; c.learnQueue[1] = MV_BODY_SLAM;
  c.learnQueue[2] = MV_HYPER_BEAM;
  return s;
}

static bool sameProfile(const PokemonSnapshot &a, const PokemonSnapshot &b) {
  return a.id == b.id && a.origin == b.origin && a.dex == b.dex && a.medals == b.medals &&
         a.ivAtk == b.ivAtk && a.ivDef == b.ivDef && a.ivSpe == b.ivSpe && a.ivHp == b.ivHp &&
         a.trAtk == b.trAtk && a.trDef == b.trDef && a.trSpe == b.trSpe && a.shiny == b.shiny &&
         !memcmp(a.nick, b.nick, sizeof(a.nick)) && !memcmp(a.moves, b.moves, sizeof(a.moves));
}

static bool sameCare(const PokemonCareState &a, const PokemonCareState &b) {
  return a.ageMinutes == b.ageMinutes && a.battleExp == b.battleExp &&
         a.farewellDeclinedAge == b.farewellDeclinedAge && a.activeTickMs == b.activeTickMs &&
         a.fullness == b.fullness && a.joy == b.joy && a.energy == b.energy &&
         a.hygiene == b.hygiene && a.weight == b.weight && a.poops == b.poops &&
         a.bond == b.bond && a.berryKnown == b.berryKnown && a.sleeping == b.sleeping &&
         a.careMistakes == b.careMistakes && a.mistakeCooldown == b.mistakeCooldown &&
         a.neglectTicks == b.neglectTicks && a.goodTicks == b.goodTicks &&
         a.bondToday == b.bondToday && a.bondAccountingDay == b.bondAccountingDay &&
         a.sleepMode == b.sleepMode && a.evoPenalty == b.evoPenalty &&
         a.evoDeclinedLv == b.evoDeclinedLv && a.lastLearnLevel == b.lastLearnLevel &&
         a.learnQCount == b.learnQCount && !memcmp(a.learnQueue, b.learnQueue, sizeof(a.learnQueue));
}

static void legacyFixture() {
  CollectionRecord record;
  uint8_t bytes[COLLECTION_RECORD_BYTES] = {};
  check(collectionDecode(V1, sizeof(V1), record) == COLLECTION_OK &&
        collectionEncode(record, bytes) == COLLECTION_OK && !memcmp(bytes, V1, sizeof(V1)),
        "production v1 reader and writer preserve the original bytes");

  PokemonSnapshot legacy = sample();
  check(snapshotDecode(V1, sizeof(V1), legacy) == SnapshotStatus::Ok &&
        sameProfile(legacy, sample()) && legacy.legacyLevel == 73 && !legacy.care,
        "v1 preserves every profile field and banked level with absent progression and care");
  Bytes target = {};
  check(snapshotEncode(legacy, target.data(), target.size()) == SnapshotStatus::InvalidArgument &&
        target == Bytes{}, "legacy data cannot be silently written as a complete v2");
  check(collectionDecode(V2, sizeof(V2), record) == COLLECTION_UNSUPPORTED_VERSION,
        "legacy collection rejects v2 records");

  // The v1 reader historically terminated the raw nickname and ignored the
  // reserved bytes. Pin that compatibility at the new public entry point too.
  memcpy(bytes, V1, sizeof(bytes));
  bytes[25] = 7;
  bytes[53] = 'X';
  PokemonRecordWire::put32(bytes + 12, PokemonRecordWire::recordCrc(bytes, sizeof(bytes)));
  check(snapshotDecode(bytes, sizeof(bytes), legacy) == SnapshotStatus::Ok &&
        sameProfile(legacy, sample()) && !legacy.care,
        "snapshot v1 adapter follows original nickname and reserved-byte rules");
}

static void progression(const PokemonCareState &care) {
  Pet pet;
  pet.begin();
  pet.dbgHatchAs(133, false);
  pet.ageMinutes = care.ageMinutes;
  pet.battleExp = care.battleExp;
  check(pet.level() == 23 && pet.levelProgressExp() == 1, "raw age and EXP cross a level together once");
  pet.dbgTick();
  check(pet.ageMinutes == 1260 && pet.battleExp == 62 && pet.levelProgressExp() == 2,
        "active time advances age independently");
  uint16_t earned = pet.awardBattleExp(BATTLE_EXP_WILD_NORMAL);
  check(earned > 0 && pet.ageMinutes == 1260 && pet.battleExp == 62u + earned &&
        pet.levelProgressExp() == 2 + earned, "battle advances EXP independently");
}

static void completeFixture() {
  PokemonSnapshot original = sample(), decoded;
  Bytes bytes = {};
  check(snapshotEncode(original, bytes.data(), bytes.size()) == SnapshotStatus::Ok &&
        !memcmp(bytes.data(), V2, bytes.size()), "complete v2 matches its golden bytes");
  check(snapshotDecode(bytes.data(), bytes.size(), decoded) == SnapshotStatus::Ok &&
        sameProfile(decoded, original) && decoded.legacyLevel == 0, "v2 restores the full profile");
  check(decoded.care && sameCare(*decoded.care, *original.care), "v2 restores every care and progression field");
  if (decoded.care) progression(*decoded.care);

  original.origin = SnapshotOrigin::Raised;
  original.care.emplace();
  check(snapshotEncode(original, bytes.data(), bytes.size()) == SnapshotStatus::Ok &&
        snapshotDecode(bytes.data(), bytes.size(), decoded) == SnapshotStatus::Ok &&
        decoded.origin == SnapshotOrigin::Raised && decoded.care &&
        sameCare(*decoded.care, *original.care), "known zero care and progression remain present");
  original.care->ageMinutes = UINT32_MAX;
  original.care->battleExp = (MAX_LEVEL - 1) * BATTLE_EXP_PER_LEVEL;
  check(snapshotEncode(original, bytes.data(), bytes.size()) == SnapshotStatus::Ok &&
        snapshotDecode(bytes.data(), bytes.size(), decoded) == SnapshotStatus::Ok &&
        decoded.care && sameCare(*decoded.care, *original.care), "age persists at full width beyond level 100");
}

static void petRoundTrip() {
  PokemonSnapshot original, captured;
  check(snapshotDecode(V2, sizeof(V2), original) == SnapshotStatus::Ok, "Pet fixture starts from v2 wire bytes");
  Pet detached;
  detached.streak = 37;
  detached.lastCareDay = 20870;
  detached.badges = 0x31;
  detached.totalMedals = 49;
  detached.dexReg[0] = 2;
  detached.screenIsOff = true;
  memcpy(detached.trainerName, "TRAINER", sizeof("TRAINER"));
  NvsStore before = nvs();
  nowMs = 100; // new session, younger than the stored tick remainder
  uint32_t nowEpoch = (original.care->bondAccountingDay + 9u) * 86400;
  check(detached.restoreSnapshot(original, nowMs, nowEpoch) == SnapshotStatus::Ok &&
        detached.level() == 23 && detached.levelProgressExp() == 1 &&
        detached.hasLearnOffer() && detached.learnOffer() == original.care->learnQueue[0],
        "v2 restores exact level progress and queued learning decisions");
  detached.syncClock(nowEpoch);
  detached.update(nowMs);
  Bytes bytes = {};
  check(detached.captureSnapshot(nowMs, captured) == SnapshotStatus::Ok &&
        snapshotEncode(captured, bytes.data(), bytes.size()) == SnapshotStatus::Ok &&
        !memcmp(bytes.data(), V2, bytes.size()), "Pet round trip is byte exact after nine inactive days");
  check(detached.streak == 37 && detached.lastCareDay == 20870 && detached.badges == 0x31 &&
        detached.totalMedals == 49 && detached.dexReg[0] == 2 && detached.screenIsOff &&
        !strcmp(detached.trainerName, "TRAINER") && detached.lastSeenEpoch == nowEpoch &&
        nvs() == before && !detached.savePending(), "restore preserves trainer state and performs no writes");
  nowMs += PET_TICK_MS - original.care->activeTickMs - 1;
  detached.update(nowMs);
  check(detached.ageMinutes == original.care->ageMinutes && detached.captureSnapshot(nowMs, captured) ==
        SnapshotStatus::Ok && captured.care->activeTickMs == 59999, "stored remainder advances to one ms before tick");
  detached.update(++nowMs);
  check(detached.ageMinutes == original.care->ageMinutes + 1 && detached.battleExp == original.care->battleExp &&
        detached.captureSnapshot(nowMs, captured) == SnapshotStatus::Ok && captured.care->activeTickMs == 0,
        "the first resumed minute advances age independently of EXP");
  detached.acceptLearn(2);
  check(detached.moves[2] == original.care->learnQueue[0] &&
        detached.learnOffer() == original.care->learnQueue[1] && nvs() == before,
        "a resumed Pokémon can accept its own pending move");

  constexpr uint32_t nearWrap = UINT32_MAX - 200;
  check(detached.restoreSnapshot(original, nearWrap, nowEpoch) == SnapshotStatus::Ok, "restore near millis rollover");
  nowMs = nearWrap + (PET_TICK_MS - original.care->activeTickMs);
  detached.update(nowMs);
  check(detached.ageMinutes == original.care->ageMinutes + 1,
        "unsigned tick rebasing also crosses millis rollover");

  PokemonSnapshot legacy;
  check(snapshotDecode(V1, sizeof(V1), legacy) == SnapshotStatus::Ok &&
        detached.restoreSnapshot(legacy, nowMs, nowEpoch) == SnapshotStatus::InvalidArgument &&
        detached.ageMinutes == original.care->ageMinutes + 1, "v1 cannot supply fabricated historical progression");
}

static void pendingState() {
  auto original = sample();
  original.dex = 133;
  original.care->ageMinutes = 3100;
  original.care->battleExp = 200;
  original.care->sleeping = false;
  original.care->fullness = original.care->joy = original.care->energy = original.care->hygiene = 80;
  original.care->careMistakes = 3;
  original.care->evoPenalty = 7;
  original.care->evoDeclinedLv = 56;
  Pet detached;
  uint32_t day = original.care->bondAccountingDay;
  detached.lastCareDay = day - 1;
  nowMs = 300;
  check(detached.restoreSnapshot(original, nowMs, day * 86400) == SnapshotStatus::Ok &&
        detached.canEvolveNow() && !detached.wantEvolveButton(), "an eligible but declined evolution remains deferred");
  const auto care = *original.care;
  detached.clean();
  PokemonSnapshot captured;
  check(detached.captureSnapshot(nowMs, captured) == SnapshotStatus::Ok &&
        detached.lastCareDay == day && captured.care->bondAccountingDay == day &&
        captured.care->bondToday == care.bondToday && detached.bond == care.bond + 4,
        "trainer streak care does not reset a Pokémon's same-day bond cap");
  detached.setClock((day + 1) * 86400);
  detached.clean();
  check(detached.captureSnapshot(nowMs, captured) == SnapshotStatus::Ok &&
        captured.care->bondAccountingDay == day + 1 && captured.care->bondToday == 1,
        "the daily bond cap resets on the next grant on a different RTC day");

  original.dex = 6;
  original.care->ageMinutes = 4500;
  check(detached.restoreSnapshot(original, nowMs, day * 86400) == SnapshotStatus::Ok &&
        detached.canFarewellNow() && !detached.wantFarewellButton(), "farewell remains deferred until its saved age");
}

static void activeCapture() {
  nowMs = 5000;
  Pet active;
  active.begin();
  active.dbgHatchAs(133, false);
  PokemonSnapshot out = sample();
  check(active.captureSnapshot(nowMs, out) == SnapshotStatus::InvalidArgument && sameProfile(out, sample()),
        "unidentified Raised Pokémon need a stable identity before capture");
  active.liveCollectionId = 927;
  active.liveOrigin = (uint8_t)SnapshotOrigin::Raised;
  active.ageMinutes = 599;
  active.battleExp = 13;
  active.lastLearnLevel = active.level() - 1;
  active.checkLearnGates();
  NvsStore before = nvs();
  check(active.captureSnapshot(nowMs + 756, out) == SnapshotStatus::Ok && active.savePending() &&
        out.id == 927 && out.origin == SnapshotOrigin::Raised && out.care->activeTickMs == 756 &&
        out.care->ageMinutes == 599 && out.care->battleExp == 13 && nvs() == before,
        "capture includes dirty in-memory progression without flushing the active save");
  check(active.captureSnapshot(nowMs + PET_TICK_MS, out) == SnapshotStatus::InvalidArgument &&
        out.care->activeTickMs == 756, "an overdue tick must be processed before capture");
  check(active.restoreSnapshot(sample(), nowMs, 0) == SnapshotStatus::InvalidArgument &&
        active.liveCollectionId == 927 && nvs() == before, "restore cannot replace a Pet with an open save");
  active.frozen = true;
  check(active.captureSnapshot(nowMs, out) == SnapshotStatus::InvalidArgument, "legacy frozen history is never promoted");
  active.frozen = false;
  active.startFarewell();
  check(active.captureSnapshot(nowMs, out) == SnapshotStatus::InvalidArgument, "farewell in progress blocks capture");
}

static void rejectsMalformed() {
  PokemonSnapshot out = sample();
  bool allTruncationsRejected = true;
  for (size_t n = 0; n < sizeof(V2); n++)
    allTruncationsRejected &= snapshotDecode(V2, n, out) == SnapshotStatus::Corrupt;
  check(allTruncationsRejected, "every truncation of a v2 record is rejected");
  uint8_t oversized[sizeof(V2) + 1] = {};
  memcpy(oversized, V2, sizeof(V2));
  check(snapshotDecode(oversized, sizeof(oversized), out) == SnapshotStatus::Corrupt &&
        snapshotDecode(nullptr, sizeof(V2), out) == SnapshotStatus::Corrupt,
        "trailing bytes and null input are rejected");
  Bytes bytes;
  memcpy(bytes.data(), V2, bytes.size());
  bytes[62] ^= 1;
  check(snapshotDecode(bytes.data(), bytes.size(), out) == SnapshotStatus::Corrupt,
        "CRC catches a change to a legal EXP value");
  memcpy(bytes.data(), V2, bytes.size());
  bytes[4]++;
  PokemonRecordWire::put32(bytes.data() + 12, PokemonRecordWire::recordCrc(bytes.data(), bytes.size()));
  check(snapshotDecode(bytes.data(), bytes.size(), out) == SnapshotStatus::UnsupportedVersion,
        "future version with valid CRC is explicit");

  const struct { size_t offset; uint8_t value; const char *field; } cases[] = {
    {6, 15, "header size"}, {8, 58, "declared record size"}, {24, 3, "origin"},
    {25, 1, "reserved byte"}, {29, 0xFF, "species"}, {30, 23, "stored v2 level"},
    {34, 32, "IV"}, {38, 101, "training"}, {41, 2, "shiny flag"},
    {53, 1, "nickname terminator"}, {54, MOVE_COUNT, "move"}, {63, 255, "battle EXP"},
    {71, 0xFF, "active tick remainder"}, {72, 101, "fullness"}, {77, 4, "poop count"},
    {79, 4, "care flags"}, {81, 61, "care cooldown"}, {82, 61, "neglect counter"},
    {83, 60, "defense counter"}, {84, 25, "daily bond counter"}, {85, 3, "sleep mode"},
    {87, 101, "declined evolution level"}, {88, 101, "last learning level"},
    {89, 9, "learning queue length"}, {90, 0, "queued move"}, {93, 1, "unused queue byte"},
  };
  for (auto bad : cases) {
    memcpy(bytes.data(), V2, bytes.size());
    bytes[bad.offset] = bad.value;
    PokemonRecordWire::put32(bytes.data() + 12, PokemonRecordWire::recordCrc(bytes.data(), bytes.size()));
    check(snapshotDecode(bytes.data(), bytes.size(), out) == SnapshotStatus::Corrupt, bad.field);
  }
  check(sameProfile(out, sample()) && out.care && sameCare(*out.care, *sample().care),
        "failed decodes leave the caller's snapshot intact");

  bytes.fill(0);
  PokemonSnapshot invalid = sample();
  invalid.id = 0;
  check(snapshotEncode(invalid, bytes.data(), bytes.size()) == SnapshotStatus::InvalidArgument &&
        snapshotEncode(out, bytes.data(), bytes.size() - 1) == SnapshotStatus::InvalidArgument &&
        bytes == Bytes{}, "invalid encodes leave the caller's buffer intact");
}

int main() {
  legacyFixture();
  completeFixture();
  rejectsMalformed();
  petRoundTrip();
  pendingState();
  activeCapture();
  return failures ? 1 : 0;
}
