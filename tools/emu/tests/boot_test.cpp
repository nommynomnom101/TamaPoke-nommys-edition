#include "boot_authority.h"
#include "audio.h"
#include "i18n.h"
#include "legacy_save.h"
#include "ownership.h"
#include "pet.h"
#include "pokemon_record_wire.h"
#include "rtcbat.h"
#include "sdmon.h"
#include "transfer.h"
#include "wild.h"
#include <SD_MMC.h>
#include <filesystem>
#include <fstream>

uint32_t g_seed = 321;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
static unsigned serialPolls = 0;
void FakeESP::restart() { std::abort(); }
int FakeSerial::available() { ++serialPolls; return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

extern Pet pet;
void setup();
void loop();

using namespace PokemonRecordWire;
using Status = SaveAuthorityStatus;
using Check = CheckpointStatus;
using Disposition = BootDisposition;
namespace fs = std::filesystem;

static constexpr uint32_t ANCHOR = 1777777777;
static constexpr uint64_t LIVE_ID = 0x1234000056780000ULL;
static constexpr uint64_t OTHER_ID = 0x1234000056780001ULL;
static int failures = 0;

static void check(bool ok, const char *what) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) ++failures;
}

static void need(bool ok) { if (!ok) { puts("Fixture setup failed"); std::abort(); } }

static const char *CARD = "boot-test-sd";
struct Fixture {
  explicit Fixture(bool collectionDirectory = true) {
    nvs().clear();
    nvsFaults().reset();
    SimSd::root = CARD;
    need(fs::create_directory(CARD));
    if (collectionDirectory) need(fs::create_directory(fs::path(CARD) / "collection"));
    SimSd::writeAttempts = 0;
    sdReady = true;
  }
  ~Fixture() {
    SimSd::failDirectoryRead = false;
    SimSd::failOpen = nullptr;
    fs::remove_all(CARD);
    SimSd::root.clear();
  }
};

#if TAMAPOKE_AUTHORITY_BOOT
static uint32_t clockSample = 0;
static uint32_t millisSample = 0;
static unsigned clockReads = 0;
static OwnershipProbe emptyOwners() {
  return {[](void *, uint64_t) -> OwnerEvidence { return {OwnerLocation::Absent}; }};
}

static BootResult runBoot(Pet &target, uint32_t nowMs = 5000) {
  const auto before = nvs();
  nvsFaults().blobWriteAttempts = nvsFaults().writeAttempts = nvsFaults().writeOpens = 0;
  SimSd::writeAttempts = 0;
  clockReads = 0;
  millisSample = nowMs;
  const auto result = bootWithAuthority(target, []() { return millisSample; },
                                       []() { ++clockReads; return clockSample; });
  if (nvs() != before || nvsFaults().blobWriteAttempts || nvsFaults().writeAttempts ||
      nvsFaults().writeOpens || SimSd::writeAttempts) {
    check(false, "boot must perform zero NVS and SD write attempts");
  }
  return result;
}

static void writeCard(const char *path, const uint8_t *data, size_t size) {
  std::ofstream out(fs::path(CARD) / path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(data), size);
  need(bool(out));
}

static SaveState waitingEgg() {
  SaveState state;
  state.player.region = 3;
  auto &e = state.lifecycle;
  e.eggTarget = 133;
  e.eggRegion = 7;
  e.eggByRegion[7] = 133;
  e.eggByRegion[3] = 252;
  e.eggAge = 1;
  e.eggTaps = 2;
  e.eggShiny = true;
  e.starterPick = true;
  e.inheritedBond = 52;
  e.eggEvoPenalty = 24;
  e.seenEpoch = ANCHOR;
  e.eggTickMs = 43000;
  return state;
}

static void legacy(bool egg = false, bool withId = true) {
  Preferences p;
  need(p.begin("tamapoke"));
  p.putBool("init", true);
  p.putShort("dexn", egg ? -1 : 133);
  p.putUInt("age", egg ? 1 : 615);
  p.putUInt("bexp", 88);
  p.putUInt("seen", ANCHOR);
  p.putShort("eggT2", 133);
  p.putUChar("gatk", 110);
  p.putUChar("gdef", 90);
  p.putUChar("gspe", 100);
  p.putString("tnam", "Legacy");
  if (!egg && withId) {
    uint8_t id[8];
    put64(id, LIVE_ID);
    p.putBytes("liveid", id, sizeof(id));
    p.putUChar("liveorg", COLLECTION_CAUGHT);
  }
}

static SaveState committedPokemon() {
  legacy();
  SaveAuthority authority;
  const auto owners = emptyOwners();
  need(authority.stageMigration(owners, nullptr).status == Status::Prepared);
  need(authority.resume(owners).status == Status::Committed);
  SaveState s;
  need(authority.inspect(owners, s).status == Status::Committed);
  need(s.lifecycle.anchorUncertain);
  // The checkpoint fixture represents a subsequent verified RTC rebase.
  s.lifecycle.anchorUncertain = false;
  strcpy(s.player.trainerName, "Checkpoint");
  s.player.region = 2;
  s.player.avatar = 4;
  s.player.language = 3;
  s.player.volume = 4;
  s.player.sound = false;
  s.player.badges[0] = 0x55;
  s.player.hardBadges[6] = 0x66;
  s.player.dex[101] = s.player.shinyDex[101] = 1;
  s.player.streak = 12;
  s.player.bestStreak = 21;
  s.player.lastCareDay = 20;
  s.player.totalMedals = 28;
  s.player.lastMilestone = 11;
  s.player.gameHi = 13;
  s.player.strHi = 14;
  s.player.spdHi = 15;
  s.player.wildDueEpoch = ANCHOR + 600;
  s.pokemon->medals = 8;
  auto &c = *s.pokemon->care;
  c.ageMinutes = 1337;
  c.battleExp = 91;
  c.activeTickMs = 42000;
  c.fullness = 42;
  c.poops = 3;
  c.mistakeCooldown = 11;
  c.bondAccountingDay = 37;
  c.bondToday = 9;
  c.lastLearnLevel = 17;
  memset(c.learnQueue, 0, sizeof(c.learnQueue));
  c.learnQCount = 2;
  c.learnQueue[0] = 1;
  c.learnQueue[1] = 2;
  need(authority.stageChange(owners, s).status == Status::Prepared);
  need(authority.resume(owners).status == Status::Committed);
  return s;
}

static void legacyEligibility() {
  Fixture f(false);
  Pet target;
  const uint32_t seed = g_seed;
  nvsFaults().missingNamespace = true;
  auto fresh = runBoot(target);
  check(fresh.legacy == LegacyEligibility::NewDevice && fresh.authority.status == Status::NewDevice &&
        fresh.disposition == Disposition::Blocked && !clockReads && nvs().empty() &&
        !fs::exists(fs::path(CARD) / "collection") && g_seed == seed,
        "verified empty card and namespace classify as fresh without creating a save");
  nvsFaults().missingNamespace = false;
  legacy();
  auto old = runBoot(target);
  SaveState projection;
  const char *key;
  need(readLegacySave(projection, key) == Status::Legacy);
  check(old.legacy == LegacyEligibility::PokemonWithId && old.authority.legacyIv == LegacyIvSource::Genes &&
        projection.pokemon->id == LIVE_ID && projection.pokemon->origin == SnapshotOrigin::Caught &&
        projection.pokemon->ivAtk == 31 && projection.pokemon->ivDef == 8 && projection.pokemon->ivSpe == 19 &&
        target.isEgg() && !clockReads, "legacy eligibility preserves historical origin, ID and gene conversion");
  nvs().erase("liveid");
  check(runBoot(target).authority.status == Status::LegacyInvalid, "half an identity blocks conversion");
  nvs().erase("liveorg");
  check(runBoot(target).legacy == LegacyEligibility::PokemonNeedsId, "historical ID absence is eligible without allocating one");
  nvs().clear();
  legacy(true);
  check(runBoot(target).legacy == LegacyEligibility::Egg && target.eggPeek() == 1,
        "existing legacy egg is classified without creating or rerolling an egg");
  nvs().erase("eggT2");
  check(runBoot(target).authority.status == Status::LegacyInvalid, "missing legacy egg target blocks conversion");
  legacy();
  nvs().erase("age");
  check(runBoot(target).authority.status == Status::LegacyInvalid, "missing historical age is incomplete legacy evidence");
}

static void hydrationAndClock() {
  Fixture f;
  const auto saved = committedPokemon();
  const auto checkPet = [&](const Pet &active, uint32_t nowMs) {
    PokemonSnapshot actual;
    uint8_t want[POKEMON_SNAPSHOT_BYTES], got[POKEMON_SNAPSHOT_BYTES];
    return active.captureSnapshot(nowMs, actual) == SnapshotStatus::Ok &&
           snapshotEncode(actual, got, sizeof(got)) == SnapshotStatus::Ok &&
           snapshotEncode(*saved.pokemon, want, sizeof(want)) == SnapshotStatus::Ok && !memcmp(got, want, sizeof(got));
  };
  Pet target;
  clockSample = 0;
  auto absent = runBoot(target);
  check(absent.disposition == Disposition::PreviewReady && absent.clock == BootClock::Unavailable &&
        absent.offline.minutes == 0 && checkPet(target, 5000),
        "exact complete Pokémon snapshot hydrates without RTC, including timing wrap, care and learn queue");
  const auto &p = saved.player;
  check(!strcmp(target.trainerName, p.trainerName) && target.avatar == p.avatar && target.region == p.region &&
        target.badges == p.badges[0] && target.badgeMask(6, true) == p.hardBadges[6] &&
        !memcmp(target.dexReg, p.dex, sizeof(p.dex)) && !memcmp(target.dexShinyReg, p.shinyDex, sizeof(p.shinyDex)) &&
        target.streak == p.streak && target.bestStreak == p.bestStreak && target.lastCareDay == p.lastCareDay &&
        target.totalMedals == p.totalMedals && target.lastMilestone == p.lastMilestone && target.gameHi == p.gameHi &&
        target.strHi == p.strHi && target.spdHi == p.spdHi && gLang == p.language && audioVolume() == p.volume &&
        audioEnabled() == p.sound && wildScheduler.nextDue() == p.wildDueEpoch,
        "independent player data and settings replace legacy values in RAM");
  clockSample = ANCHOR - 120;
  auto backwards = runBoot(target);
  check(backwards.clock == BootClock::BeforeAnchor && backwards.offline.nextEpoch == ANCHOR &&
        backwards.offline.minutes == 0 && target.lastSeenEpoch == ANCHOR,
        "earlier RTC retains saved anchor without age progression");
  clockSample = ANCHOR + 25 * 24 * 60 * 60;
  auto forwards = runBoot(target, 90000);
  Pet restarted;
  auto repeated = runBoot(restarted, 30000);
  check(forwards.clock == BootClock::Verified && forwards.offline.minutes == 14 * 24 * 60 &&
        forwards.offline.nextEpoch == clockSample && repeated.offline.minutes == forwards.offline.minutes &&
        target.lastSeenEpoch == ANCHOR && restarted.lastSeenEpoch == ANCHOR &&
        checkPet(target, 90000) && checkPet(restarted, 30000),
        "advanced RTC plans a capped interval and repeated boots apply zero duplicate age");

  const auto committed = nvs();
  Pet alreadyOpen;
  alreadyOpen.begin();
  nvs() = committed;
  alreadyOpen.speciesId = 25;
  const auto rejected = runBoot(alreadyOpen);
  check(rejected.hydrationFailed && rejected.disposition == Disposition::Blocked && alreadyOpen.speciesId == 25 &&
        nvs() == committed, "failed hydration cannot change active RAM or authoritative NVS");
}

static void checkpoints() {
  Fixture f;
  Pet target;
  target.speciesId = 25; // A blocked selection must leave the caller's RAM alone.
  SaveAuthority authority;
  auto egg = waitingEgg();
  need(authority.stageInitial(emptyOwners(), egg).status == Status::Prepared);
  nvsFaults().failWrites.insert(PLAYER_CHECKPOINT_KEY_A);
  need(authority.resume(emptyOwners()).status == Status::PersistenceFailed);
  nvsFaults().reset();
  const auto prepared = runBoot(target);
  check(prepared.authority.status == Status::Prepared && prepared.disposition == Disposition::RecoveryRequired &&
        target.speciesId == 25 && !clockReads, "partially committed intent is preserved without replay or hydration");
  SaveAuthority recovered;
  need(recovered.resume(emptyOwners()).status == Status::Committed);
  const auto seed = g_seed;
  auto intact = runBoot(target);
  check(intact.disposition == Disposition::PreviewReady && intact.offline.activeTickMs == egg.lifecycle.eggTickMs &&
        target.isEgg() && target.eggPeek() == 133 && target.eggIsShiny() && target.ageMinutes == 1 &&
        target.eggCracks() == 2 && target.awaitingStarter() && target.region == 3 && target.activeEggRegion() == 7 &&
        target.eggByRegion[3] == 252 && target.eggByRegion[7] == 133 && target.bond == 52 && target.evoPenalty() == 24 &&
        g_seed == seed, "committed egg preserves the exact roll, selected region, preference, cracks and timing");
  nvs().at(SAVE_AUTHORITY_KEY_A)[22] ^= 1; // Damaged retained intent, complete commit in B.
  const auto fallback = runBoot(target);
  check(fallback.disposition == Disposition::PreviewReady && fallback.damagedPeer,
        "intact authority and exact members allow preview when the redundant peer is damaged");
  const auto goodCommit = nvs().at(SAVE_AUTHORITY_KEY_B);
  nvs().at(SAVE_AUTHORITY_KEY_B)[22] ^= 1;
  const auto unusable = runBoot(target);
  check(unusable.authority.authority.status == Check::Corrupt && unusable.disposition == Disposition::Blocked,
        "two unusable authority slots block with no fallthrough to legacy");
  nvs()[SAVE_AUTHORITY_KEY_B] = goodCommit;
  nvs()[SAVE_AUTHORITY_KEY_A] = goodCommit;
  check(runBoot(target).authority.authority.status == Check::AmbiguousGeneration, "conflicting authority generations block");
  auto &future = nvs().at(SAVE_AUTHORITY_KEY_A);
  put16(future.data() + 4, 3);
  put32(future.data() + 12, recordCrc(future.data(), future.size()));
  check(runBoot(target).authority.authority.status == Check::UnsupportedVersion, "future checkpoint blocks even with a known peer");
  nvs().erase(SAVE_AUTHORITY_KEY_A);
  nvs().erase(SAVE_AUTHORITY_KEY_B);
  check(runBoot(target).authority.status == Status::OrphanCheckpoints, "valid older or standalone members are existing checkpoint evidence");
}

static void restoreConflicts() {
  Fixture f;
  const auto state = committedPokemon();
  Pet target;
  const auto source = nvs();
  nvs().at(PLAYER_CHECKPOINT_KEY_A)[50] ^= 1; // A is older, B is exact.
  check(runBoot(target).damagedPeer, "damage to the older player slot leaves the committed player available");
  nvs() = source;
  nvs().at(PLAYER_CHECKPOINT_KEY_B)[50] ^= 1;
  auto mismatch = runBoot(target);
  check(mismatch.disposition == Disposition::Blocked && mismatch.authority.status == Status::ReferenceMismatch,
        "a valid older player frame cannot substitute for a damaged exact member");
  nvs() = source;
  nvsFaults().failReads.insert(POKEMON_CHECKPOINT_KEY_A);
  check(runBoot(target).authority.pokemon.status == Check::NvsReadError, "an unreadable inactive key blocks checkpoint reconciliation");
  nvsFaults().reset();

  SaveState newer = state;
  newer.player.volume = 5;
  SaveAuthority authority;
  need(authority.stageChange(emptyOwners(), newer).status == Status::Prepared);
  need(authority.resume(emptyOwners()).status == Status::Committed);
  const auto newerBackup = nvs();
  nvs() = source;
  nvs()[PLAYER_CHECKPOINT_KEY_A] = newerBackup.at(PLAYER_CHECKPOINT_KEY_A);
  check(runBoot(target).authority.status == Status::ReferenceMismatch,
        "mixed restore blocks a newer unbound member even when the exact older one is readable");
  nvs() = newerBackup;
  nvs()[SAVE_AUTHORITY_KEY_A] = source.at(SAVE_AUTHORITY_KEY_A);
  check(runBoot(target).authority.status == Status::ReferenceMismatch,
        "mixed restore blocks when the retained intent belongs to another commit");
}

static void putRecord(const char *path, const CollectionRecord &r) {
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  need(collectionEncode(r, bytes) == COLLECTION_OK);
  writeCard(path, bytes, sizeof(bytes));
}

static void putJournal(TransferOperation op, const CollectionRecord &r) {
  std::vector<uint8_t> tx(16 + 2 * COLLECTION_RECORD_BYTES);
  memcpy(tx.data(), "TPT1", 4);
  put16(tx.data() + 4, 1);
  put16(tx.data() + 6, (uint16_t)tx.size());
  tx[12] = op;
  tx[13] = 1;
  need(collectionEncode(r, tx.data() + 16) == COLLECTION_OK);
  if (op == TRANSFER_EXCHANGE) {
    tx[15] = 1;
    auto other = r;
    other.id = OTHER_ID;
    need(collectionEncode(other, tx.data() + 16 + COLLECTION_RECORD_BYTES) == COLLECTION_OK);
  }
  uint32_t crc = UINT32_MAX;
  for (uint8_t b : tx) {
    crc ^= b;
    for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & -(int32_t)(crc & 1));
  }
  put32(tx.data() + 8, ~crc);
  nvs()["xfer"] = tx;
}

static void putParty(const CollectionRecord &r) {
  Party fixture;
  fixture.begin();
  need(fixture.commitTransferSlot(0, r.mon, {r.id, partyMonFingerprint(r.mon), (uint8_t)r.origin}));
}

static void ownershipAndJournals() {
  Fixture f;
  auto state = committedPokemon();
  const auto profile = checkpointBankedProfile(*state.pokemon);
  const char *live = "collection/1234000056780000.pkm";
  Pet target;
  for (auto op : {TRANSFER_WITHDRAW, TRANSFER_DEPOSIT, TRANSFER_EXCHANGE}) {
    putJournal(op, profile);
    const auto pending = runBoot(target);
    check(pending.authority.status == Status::TransferPending && pending.disposition == Disposition::RecoveryRequired &&
          nvs().count("xfer") && target.isEgg() && !clockReads,
          op == TRANSFER_WITHDRAW ? "pending withdrawal blocks" :
          op == TRANSFER_DEPOSIT ? "pending deposit blocks" : "pending exchange blocks");
  }
  nvs()["xfer"][0] ^= 1;
  check(runBoot(target).authority.status == Status::TransferInvalid, "invalid TPT1 stays in place");
  nvs().erase("xfer");

  putRecord(live, profile);
  auto owned = runBoot(target);
  check(owned.authority.status == Status::OwnershipConflict && target.isEgg(), "SD-owned stable ID cannot become active");
  need(fs::remove(fs::path(CARD) / live));
  putParty(profile);
  owned = runBoot(target);
  check(owned.authority.status == Status::OwnershipConflict && target.isEgg(), "Party-owned stable ID cannot become active");
  const auto roster = nvs();
  nvs().at("pmeta")[0] ^= 1;
  check(runBoot(target).inventory == BootInventory::PartyUnverified, "corrupt TPI1 blocks ownership");
  nvs() = roster;
  auto other = profile;
  other.id = OTHER_ID;
  putParty(other);
  putRecord("collection/1234000056780001.pkm", other);
  const auto duplicate = runBoot(target);
  check(duplicate.inventory == BootInventory::Duplicate && duplicate.duplicate == OTHER_ID && target.isEgg(),
        "duplicate Party/SD identity blocks even when it belongs to an unrelated Pokémon");
}

static void farewellAndSd() {
  Fixture f;
  auto state = committedPokemon();
  SaveAuthority authority;
  Pet target;
  state.lifecycle.ending = Ending::Farewell;
  need(authority.stageChange(emptyOwners(), state).status == Status::Prepared);
  need(authority.resume(emptyOwners()).status == Status::Committed);
  const auto ending = runBoot(target);
  check(ending.ending == Ending::Farewell && ending.disposition == Disposition::RecoveryRequired && !clockReads,
        "an unfinished active ceremony stays paused");
  state.lifecycle = waitingEgg().lifecycle;
  state.lifecycle.starterPick = false;
  state.lifecycle.handover = true;
  state.lifecycle.ending = state.lifecycle.lastEnd = Ending::Farewell;
  need(authority.stageChange(emptyOwners(), state).status == Status::Prepared);
  need(authority.resume(emptyOwners()).status == Status::HandoverPending);
  const auto profile = checkpointBankedProfile(*state.pokemon);
  nvs()["fare"].resize(COLLECTION_RECORD_BYTES);
  need(collectionEncode(profile, nvs()["fare"].data()) == COLLECTION_OK);
  const auto pending = runBoot(target);
  check(pending.authority.status == Status::HandoverPending && pending.disposition == Disposition::RecoveryRequired &&
        target.isEgg() && target.eggPeek() == 1 && !clockReads,
        "matching fare marker with unstored outgoing Pokémon exposes neither outgoing Pokémon nor egg");
  putRecord("collection/1234000056780000.pkm", profile);
  const auto stored = runBoot(target);
  check(stored.authority.status == Status::HandoverStored && stored.disposition == Disposition::RecoveryRequired &&
        nvs().count("fare") && target.eggPeek() == 1, "durable handover destination still requires acknowledgement");

  sdReady = false;
  check(runBoot(target).inventory == BootInventory::SdUnavailable && !clockReads, "absent SD is unknown ownership");
  sdReady = true;
  SimSd::failDirectoryRead = true;
  check(runBoot(target).sd == COLLECTION_IO_ERROR, "inaccessible directory is distinguishable from empty SD");
  SimSd::failDirectoryRead = false;
  SimSd::failOpen = "/collection/1234000056780000.pkm";
  check(runBoot(target).sd == COLLECTION_IO_ERROR, "unreadable SD record blocks selection");
  SimSd::failOpen = nullptr;
  uint8_t broken = 0;
  writeCard("collection/1234000056780000.pkm", &broken, 1);
  check(runBoot(target).sd == COLLECTION_CORRUPT, "corrupted SD record blocks selection");
  putRecord("collection/1234000056780000.pkm", profile);
  putRecord("collection/1234000056780000.new", profile);
  const auto artifact = runBoot(target);
  check(artifact.inventory == BootInventory::SdRecovery && artifact.disposition == Disposition::RecoveryRequired &&
        fs::exists(fs::path(CARD) / "collection/1234000056780000.new"), "SD recovery artifact stays intact");
  need(fs::remove(fs::path(CARD) / "collection/1234000056780000.new"));
  need(fs::create_directory(fs::path(CARD) / "collection/migration"));
  writeCard("collection/migration/handoff.new", &broken, 1);
  check(runBoot(target).inventory == BootInventory::SdRecovery, "interrupted Box handoff stays intact");
}

static void sketchBoot() {
  Fixture f(false);
  auto state = committedPokemon();
  const auto before = nvs();
  nvsFaults().reset();
  rtcSetEpoch(ANCHOR + 4000);
  setup();
  const auto oldAge = pet.ageMinutes;
  for (int i = 0; i < 3; ++i) loop();
  check(pet.speciesId == 133 && pet.liveCollectionId == LIVE_ID && oldAge == state.pokemon->care->ageMinutes &&
        pet.ageMinutes == oldAge && !strcmp(pet.trainerName, "Checkpoint") && nvs() == before &&
        !nvsFaults().blobWriteAttempts && !nvsFaults().writeAttempts && !nvsFaults().writeOpens &&
        !SimSd::writeAttempts && !serialPolls && !fs::exists(fs::path(CARD) / "collection"),
        "flag ON sketch setup and loop hydrate the real Pet and bypass all legacy writers");

  nvs()[SAVE_AUTHORITY_KEY_A] = {1};
  nvs()[SAVE_AUTHORITY_KEY_B] = {2};
  const auto broken = nvs();
  pet = Pet{}; // Boot this fixture into a fresh in-memory Pet.
  setup();
  loop();
  check(pet.isEgg() && pet.eggPeek() == 1 && nvs() == broken && !nvsFaults().writeOpens &&
        !SimSd::writeAttempts && !serialPolls, "flag ON sketch cannot fall through when the authority is corrupt");

  nvs()[OWNERSHIP_JOURNAL_KEY] = {3};
  const auto pending = nvs();
  setup();
  loop();
  check(nvs() == pending && !nvsFaults().writeOpens && !SimSd::writeAttempts && !serialPolls,
        "read-only preview leaves pending versioned ownership untouched");
}
#endif

int main() {
#if TAMAPOKE_AUTHORITY_BOOT
  legacyEligibility();
  hydrationAndClock();
  checkpoints();
  restoreConflicts();
  ownershipAndJournals();
  farewellAndSd();
  sketchBoot();
#else
  Fixture f;
  setup();
  check(nvs().count("init") && nvs().count("eggT2") && nvs().count("pmeta") && nvs().count("seen") &&
        nvs().count("wdue") && pet.isEgg() && pet.awaitingStarter() && nvsFaults().writeOpens && SimSd::writeAttempts,
        "default sketch uses existing first boot, Party, Collection, clock and scheduler paths");
  for (const char *key : {SAVE_AUTHORITY_KEY_A, PLAYER_CHECKPOINT_KEY_B, OWNERSHIP_ROSTER_KEY}) {
    nvs()[key] = {1};
    const auto saved = nvs();
    nvsFaults().reset();
    SimSd::writeAttempts = 0;
    setup();
    loop();
    check(nvs() == saved && !nvsFaults().writeOpens && !SimSd::writeAttempts,
          "default sketch blocks legacy writers when checkpoint or ownership evidence exists");
    nvs().erase(key);
  }
#endif
  return failures ? 1 : 0;
}
