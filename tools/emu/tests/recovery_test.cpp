#include "pet.h"
#include "pokemon_record_wire.h"
#include "save.h"
#include "save_authority.h"
#include "transfer.h"
#include <SD_MMC.h>
#include <filesystem>
#include <fstream>
#include <iterator>

uint32_t g_seed = 942;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false, sdReady = true, sdBackupActive = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { std::abort(); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}

using namespace PokemonRecordWire;
using Status = SaveAuthorityStatus;
using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;
constexpr uint32_t ANCHOR = 1777777777;
constexpr uint64_t LIVE_ID = 0x1234000056780000ULL, PARTY_ID = 91, SD_ID = 92;
constexpr RecoveryOptions paired{RecoveryProvenance::MatchedFixture, ANCHOR + 240};
static int failures = 0;

static void check(bool ok, const char *message) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", message);
  if (!ok) ++failures;
}
#define need(condition) do { if (!(condition)) { \
  fprintf(stderr, "Fixture failure at line %d: %s\n", __LINE__, #condition); std::abort(); } } while (false)

static std::string path(uint64_t id, const char *suffix = ".pkm") {
  char buf[48];
  snprintf(buf, sizeof(buf), "/collection/%016llx%s", (unsigned long long)id, suffix);
  return buf;
}

static Bytes readFile(uint64_t id, const char *suffix = ".pkm") {
  std::ifstream in(SimSd::root + path(id, suffix), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

static void recordFile(uint64_t id, const Bytes &bytes, const char *suffix = ".pkm") {
  std::ofstream out(SimSd::root + path(id, suffix), std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  need(bool(out));
}

static void reboot() {
  afterPersistentOperation = nullptr;
  nvsFaults().reset();
  SimSd::failOpen = SimSd::failRename = SimSd::failRemove = SimSd::shortRead = SimSd::shortWrite = nullptr;
  SimSd::failDirectoryRead = false;
  SimSd::writeAttempts = 0;
  collection = SdCollection{};
  sdReady = true;
  sdBackupActive = false;
}

struct Fixture {
  std::string root;
  explicit Fixture(bool makeCollection = true) {
    reboot();
    nvs().clear();
    static unsigned index;
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    root = "replay-" + std::to_string(time) + "-" + std::to_string(++index);
    SimSd::root = root;
    need(fs::create_directory(root));
    if (makeCollection) need(fs::create_directory(root + "/collection"));
  }
  ~Fixture() {
    reboot();
    fs::remove_all(root);
    SimSd::root.clear();
  }
};

static PartyMon mon(int16_t dex = 133, uint16_t level = 37) {
  PartyMon p;
  p.dex = dex;
  p.level = level;
  p.ivAtk = 31;
  p.medals = 19;
  p.moves[0] = 1;
  strcpy(p.nick, "Banked");
  return p;
}

static Bytes profile(uint64_t id, const PartyMon &p, CollectionOrigin origin = COLLECTION_RAISED) {
  Bytes bytes(COLLECTION_RECORD_BYTES);
  need(collectionEncode({id, origin, p}, bytes.data()) == COLLECTION_OK);
  return bytes;
}

static void legacy(bool egg = false, uint64_t id = 0) {
  Preferences prefs;
  need(prefs.begin("tamapoke"));
  prefs.putBool("init", true);
  prefs.putShort("dexn", egg ? -1 : 133);
  prefs.putUInt("age", egg ? 1 : 765);
  prefs.putUInt("bexp", 687);
  prefs.putUInt("seen", ANCHOR);
  prefs.putUChar("gatk", 110);
  prefs.putUChar("gdef", 90);
  prefs.putUChar("gspe", 100);
  prefs.putUChar("tdef", 95);
  prefs.putUChar("reg", 3);
  prefs.putUInt("wdue", ANCHOR + 170);
  prefs.putString("tnam", "Legacy");
  prefs.putUShort("strk", 34);
  prefs.putUShort("tmedal", 52);
  prefs.putShort("eggT2", 252);
  prefs.putUChar("crack", 2);
  prefs.putBool("eshy", true);
  prefs.putBool("stpk", egg);
  prefs.putBool("bk", true);
  prefs.putUChar("bond", 29);
  uint8_t rolls[16] = {};
  put16(rolls + 6, 252);
  put16(rolls + 14, 133);
  prefs.putBytes("eggR", rolls, sizeof(rolls));
  if (id) {
    uint8_t wire[8];
    put64(wire, id);
    prefs.putBytes("liveid", wire, sizeof(wire));
    prefs.putUChar("liveorg", COLLECTION_CAUGHT);
  }
}

static void partySlot(uint8_t slot, uint64_t id, const PartyMon &p) {
  party.begin();
  need(party.commitTransferSlot(slot, p, {id, partyMonFingerprint(p), COLLECTION_RAISED}));
}

static Bytes backup() {
  Bytes wire(saveExportSize());
  need(!wire.empty() && saveExport(wire.data(), wire.size()) == wire.size());
  return wire;
}

static void restoreToBlankFixture(const Bytes &wire) {
  // Exercise the existing TKPS parser in an empty in-memory namespace.
  nvs().clear();
  reboot();
  need(saveImport(wire.data(), wire.size()));
}

static bool preserves(const NvsStore &before) {
  for (const auto &[key, value] : before) {
    const auto it = nvs().find(key);
    if (it == nvs().end() || it->second != value) return false;
  }
  return true;
}

struct Candidates {
  unsigned calls = 0;
  static uint64_t next(void *context) {
    auto &self = *static_cast<Candidates *>(context);
    switch (++self.calls) {
      case 1: return PARTY_ID;
      case 2: return SD_ID;
      default: return LIVE_ID;
    }
  }
};

struct PowerCut {};
static std::vector<std::pair<std::string, std::string>> writes;
static size_t cutAfter;
static void trace(const char *operation, const char *key) {
  writes.emplace_back(operation, key);
  if (writes.size() == cutAfter) throw PowerCut{};
}

template <typename Action>
static bool recordWrites(size_t cut, Action action) {
  writes.clear();
  cutAfter = cut;
  afterPersistentOperation = trace;
  bool interrupted = false;
  try { action(); } catch (const PowerCut &) { interrupted = true; }
  afterPersistentOperation = nullptr;
  return interrupted;
}

static bool committedMon(const RecoveryResult &result) {
  return result.authority.status == Status::Committed && result.state && result.state->pokemon &&
      result.state->pokemon->id == LIVE_ID && result.state->pokemon->care->ageMinutes == 765 &&
      result.state->pokemon->care->battleExp == 687;
}

static void migration() {
  size_t boundaries = 0;
  bool ok = true;
  for (size_t cut = 0; cut <= boundaries; ++cut) {
    Fixture card;
    legacy();
    partySlot(0, PARTY_ID, mon());
    const auto sdOriginal = profile(SD_ID, mon(25));
    recordFile(SD_ID, sdOriginal);
    restoreToBlankFixture(backup());
    const auto before = nvs();
    Candidates ids;
    RecoveryResult result;
    const bool interrupted = recordWrites(cut, [&] {
      result = SaveAuthority{}.convertLegacy(paired, Candidates::next, &ids);
    });
    if (cut == 0) boundaries = writes.size();
    else need(interrupted);
    reboot();
    result = SaveAuthority{}.convertLegacy(paired, Candidates::next, &ids);
    ok &= committedMon(result) && ids.calls == 3 && !result.clock && preserves(before) &&
          readFile(SD_ID) == sdOriginal && SimSd::writeAttempts == 0;
    if (result.state && result.state->pokemon) {
      const auto &p = *result.state->pokemon;
      ok &= p.origin == SnapshotOrigin::Raised && p.ivAtk == 31 && p.ivDef == 8 && p.ivSpe == 19 &&
            p.ivHp == 16 && p.trDef == Pet::trMaxFor(8) && p.care->berryKnown && p.care->bond == 29 &&
            result.state->player.streak == 34 && result.state->player.totalMedals == 52 &&
            result.state->player.wildDueEpoch == ANCHOR + 170;
    }
    reboot();
    ok &= committedMon(SaveAuthority{}.replay(paired)) && nvsFaults().blobWriteAttempts == 0 &&
          SimSd::writeAttempts == 0;
  }
  printf("Migration successful-operation reboot boundaries: %zu\n", boundaries);
  check(ok && boundaries == 8, "TKPS legacy migration preserves data and the staged ID over every NVS set and commit");

  const char *keys[] = {SAVE_AUTHORITY_KEY_A, PLAYER_CHECKPOINT_KEY_A,
                        POKEMON_CHECKPOINT_KEY_A, SAVE_AUTHORITY_KEY_B};
  ok = true;
  for (const auto *key : keys) for (unsigned fault = 0; fault < 4; ++fault) {
    Fixture card;
    legacy();
    const auto before = nvs();
    unsigned candidates = 0;
    auto next = [](void *ctx) -> uint64_t { ++*static_cast<unsigned *>(ctx); return LIVE_ID; };
    if (fault == 0) nvsFaults().failWrites.insert(key);
    if (fault == 1) nvsFaults().shortBlobWrites[key] = 11;
    if (fault == 2) nvsFaults().failBlobCommits.insert(key);
    if (fault == 3) nvsFaults().loseReadback.insert(key);
    SaveAuthority attempt;
    ok &= attempt.convertLegacy(paired, next, &candidates).authority.status == Status::PersistenceFailed;
    ok &= attempt.replay(paired).authority.status == Status::WriteSuspended && preserves(before);
    reboot();
    const auto resumed = SaveAuthority{}.convertLegacy(paired, next, &candidates);
    if (key == keys[0] && fault == 1) {
      ok &= resumed.authority.status == Status::CheckpointError && !resumed.state && candidates == 1;
    } else {
      ok &= committedMon(resumed) && candidates == (key == keys[0] && fault == 0 ? 2u : 1u);
    }
  }
  check(ok, "16 NVS write refusal, tear, commit failure and readback failures converge or preserve damaged intent");

  {
    Fixture card;
    legacy(true);
    nvs()["spec"] = {255};
    nvs()["eggT"] = {0};
    nvs().erase("dexn");
    nvs().erase("eggT2");
    const auto saved = backup();
    restoreToBlankFixture(saved);
    const auto result = SaveAuthority{}.convertLegacy(paired, nullptr);
    check(result.state && !result.state->pokemon && result.state->lifecycle.eggTarget == 4 &&
          result.state->lifecycle.eggRegion == 3 && result.state->lifecycle.eggByRegion[7] == 133 &&
          result.state->lifecycle.eggByRegion[3] == 252 && result.state->lifecycle.starterPick &&
          result.state->lifecycle.eggAge == 1 && result.state->lifecycle.eggTaps == 2 &&
          result.state->lifecycle.eggShiny && result.state->lifecycle.inheritedBond == 29 &&
          !nvs().count(POKEMON_CHECKPOINT_KEY_A), "legacy egg retains historical target, rolls, starter, region and cracks");
  }
  {
    Fixture card;
    legacy(false, LIVE_ID);
    nvs()["ivat"] = {27}; nvs()["ivdf"] = {25}; nvs()["ivsp"] = {23}; nvs()["ivhp"] = {21};
    const auto result = SaveAuthority{}.convertLegacy(paired, nullptr);
    check(committedMon(result) && result.state->pokemon->origin == SnapshotOrigin::Caught &&
          result.state->pokemon->ivAtk == 27 && result.state->pokemon->ivDef == 25 &&
          result.state->pokemon->ivSpe == 23 && result.state->pokemon->ivHp == 21,
          "conversion preserves the existing identity, origin and recorded IVs");
  }
}

static void seedTransfer(TransferOperation operation) {
  legacy(true);
  const auto incoming = mon(25);
  if (operation != TRANSFER_DEPOSIT) recordFile(SD_ID, profile(SD_ID, incoming));
  if (operation != TRANSFER_WITHDRAW) partySlot(0, PARTY_ID, mon());
  else party.begin();
  need(collection.begin() == COLLECTION_OK);
  need(transfers.begin() == TRANSFER_NO_PENDING);
  need(recordWrites(1, [=] {
    if (operation == TRANSFER_DEPOSIT) transfers.deposit(0);
    else if (operation == TRANSFER_WITHDRAW) transfers.withdraw(SD_ID, 0);
    else transfers.exchange(SD_ID, 0);
  }));
  need(writes[0] == std::make_pair(std::string("putBytes"), std::string("xfer")));
  reboot();
}

static bool transferDone(TransferOperation op, const RecoveryResult &r) {
  if (r.authority.status != Status::Legacy || r.state || nvs().count("xfer")) return false;
  Party::SavedRoster roster;
  if (Party::readSavedRoster(roster)) return false;
  return roster.identities[0].id == (op == TRANSFER_DEPOSIT ? 0 : SD_ID) &&
      readFile(PARTY_ID) == (op == TRANSFER_WITHDRAW ? Bytes{} : profile(PARTY_ID, mon())) &&
      readFile(SD_ID).empty() && collection.inspectBootStorage() == COLLECTION_OK;
}

static void transferCuts() {
  constexpr TransferOperation operations[] = {TRANSFER_DEPOSIT, TRANSFER_WITHDRAW, TRANSFER_EXCHANGE};
  bool ok = true;
  size_t total = 0;
  for (const auto op : operations) {
    size_t boundaries = 0;
    for (size_t cut = 0; cut <= boundaries; ++cut) {
      Fixture card;
      seedTransfer(op);
      restoreToBlankFixture(backup());
      RecoveryResult result;
      const bool interrupted = recordWrites(cut, [&] { result = SaveAuthority{}.replay(paired); });
      if (cut == 0) {
        boundaries = writes.size();
        ok &= transferDone(op, result);
        continue;
      }
      need(interrupted);
      const auto write = writes.back();
      reboot();
      result = SaveAuthority{}.replay(paired);
      if (write.first == "create") {
        ok &= result.authority.status == Status::OwnershipConflict && !result.state && nvs().count("xfer") &&
              fs::exists(SimSd::root + path(PARTY_ID, ".new"));
      } else ok &= transferDone(op, result);
    }
    total += boundaries;
  }
  printf("Transfer successful-operation reboot boundaries: %zu\n", total);
  check(ok && total == 21, "deposit, withdrawal and exchange replay all TPT1 cuts through actual Party and SD code");

  ok = true;
  for (const char *key : {"party", "pmeta", "xfer"}) for (bool readback : {false, true}) {
    if (readback && !strcmp(key, "xfer")) continue;
    Fixture card;
    seedTransfer(TRANSFER_EXCHANGE);
    if (readback) nvsFaults().loseReadback.insert(key);
    else nvsFaults().failWrites.insert(key);
    const auto result = SaveAuthority{}.replay(paired);
    ok &= result.authority.status == Status::PersistenceFailed && nvs().count("xfer");
    reboot();
    ok &= transferDone(TRANSFER_EXCHANGE, SaveAuthority{}.replay(paired));
  }
  check(ok, "Party, pmeta, and TPT1 cleanup write failures retain the journal and reconcile on reboot");

  ok = true;
  for (unsigned fault = 0; fault < 7; ++fault) {
    Fixture card;
    seedTransfer(TRANSFER_EXCHANGE);
    const auto fresh = path(PARTY_ID, ".new"), live = path(SD_ID), deleted = path(SD_ID, ".del");
    if (fault == 0) SimSd::failOpen = fresh.c_str();
    if (fault == 1) SimSd::shortWrite = fresh.c_str();
    if (fault == 2) SimSd::failRename = fresh.c_str();
    if (fault == 3) SimSd::failRename = live.c_str();
    if (fault == 4) SimSd::failRemove = deleted.c_str();
    if (fault == 5) SimSd::failOpen = live.c_str();
    if (fault == 6) SimSd::shortRead = live.c_str();
    const auto result = SaveAuthority{}.replay(paired);
    ok &= !result.state && nvs().count("xfer");
    reboot();
    ok &= transferDone(TRANSFER_EXCHANGE, SaveAuthority{}.replay(paired));
  }
  check(ok, "SD open, short write, promotion, deletion and read verification failures remain retryable");
}

static void seedHandover(Ending ending, bool fare) {
  legacy(false, LIVE_ID);
  SaveAuthority coordinator;
  const auto start = coordinator.convertLegacy(paired, nullptr);
  need(committedMon(start));
  SaveState next;
  next.player = start.state->player;
  next.pokemon = start.state->pokemon;
  auto &life = next.lifecycle;
  life.handover = true;
  life.ending = life.lastEnd = ending;
  life.eggTarget = 152;
  life.eggByRegion[0] = 152;
  life.eggRegion = 0;
  life.eggShiny = true;
  life.eggTaps = 2;
  life.eggAge = 1;
  life.eggTickMs = 34679;
  life.seenEpoch = ANCHOR;
  const OwnershipProbe owners{inspectSavedOwnership};
  need(coordinator.stageChange(owners, next).status == Status::Prepared);
  if (fare) {
    const auto banked = checkpointBankedProfile(*next.pokemon);
    nvs()["fare"] = profile(banked.id, banked.mon, banked.origin);
  }
  reboot();
}

static bool handoverDone(const RecoveryResult &r, Ending ending) {
  PokemonSnapshot banked;
  const auto &egg = r.state;
  return r.authority.status == Status::Committed && egg && !egg->pokemon && !egg->lifecycle.handover &&
    egg->lifecycle.ending == Ending::None && egg->lifecycle.lastEnd == ending &&
    egg->lifecycle.eggTarget == 152 && egg->lifecycle.eggShiny && egg->lifecycle.eggTaps == 2 &&
    egg->lifecycle.eggAge == 1 && egg->lifecycle.eggTickMs == 34679 && r.clock && !r.clock->minutes &&
    r.clock->nextEpoch == paired.verifiedRtcEpoch && !nvs().count("fare") &&
    collection.readSnapshot(LIVE_ID, banked) == COLLECTION_OK && banked.care &&
    banked.care->ageMinutes == 765 && banked.care->battleExp == 687 && banked.origin == SnapshotOrigin::Caught;
}

static void handoverCuts() {
  bool ok = true;
  size_t total = 0;
  for (const auto ending : {Ending::Farewell, Ending::Release}) {
    size_t boundaries = 0;
    for (size_t cut = 0; cut <= boundaries; ++cut) {
      Fixture card(ending == Ending::Farewell);
      const bool fare = ending == Ending::Farewell;
      seedHandover(ending, fare);
      RecoveryResult result;
      const bool interrupted = recordWrites(cut, [&] { result = SaveAuthority{}.replay(paired); });
      if (cut == 0) {
        boundaries = writes.size();
        ok &= handoverDone(result, ending);
        continue;
      }
      need(interrupted);
      const auto write = writes.back();
      reboot();
      result = SaveAuthority{}.replay(paired);
      if (write.first == "create") {
        ok &= !result.state && fs::exists(SimSd::root + path(LIVE_ID, ".new")) &&
              nvs().count("fare") == static_cast<size_t>(fare);
      } else {
        ok &= handoverDone(result, ending);
        reboot();
        ok &= handoverDone(SaveAuthority{}.replay(paired), ending) &&
              nvsFaults().blobWriteAttempts == 0 && SimSd::writeAttempts == 0;
      }
    }
    total += boundaries;
  }
  printf("Handover successful-operation reboot boundaries: %zu\n", total);
  check(ok && total == 22, "farewell and release replay through v2 banking, egg commit, and farewell cleanup");

  {
    Fixture card;
    seedHandover(Ending::Farewell, true);
    nvsFaults().failWrites.insert("fare");
    const auto r = SaveAuthority{}.replay(paired);
    const auto banked = readFile(LIVE_ID);
    check(!r.state && r.authority.status == Status::PersistenceFailed && nvs().count("fare") &&
          banked.size() == POKEMON_SNAPSHOT_BYTES, "farewell marker persists until committed egg and banked snapshot verify");
    reboot();
    check(handoverDone(SaveAuthority{}.replay(paired), Ending::Farewell) && readFile(LIVE_ID) == banked,
          "cleanup of an acknowledged farewell leaves exact SD bytes untouched");
  }
}

static void backupsAndClock() {
  Fixture card;
  legacy(false, LIVE_ID);
  SaveAuthority store;
  const auto migrated = store.convertLegacy(paired, nullptr);
  need(committedMon(migrated));
  SaveState next = *migrated.state;
  next.lifecycle.anchorUncertain = false;
  next.pokemon->care->activeTickMs = 43125;
  strcpy(next.player.trainerName, "Checkpoint");
  const OwnershipProbe owners{inspectSavedOwnership};
  need(store.stageChange(owners, next).status == Status::Prepared);
  need(store.replay(paired).authority.status == Status::Committed);
  auto coherent = backup();
  restoreToBlankFixture(coherent);
  const auto r = SaveAuthority{}.replay(paired);
  check(committedMon(r) && !strcmp(r.state->player.trainerName, "Checkpoint") &&
        r.clock && r.clock->minutes == 4 && r.clock->activeTickMs == 43125 && nvsFaults().blobWriteAttempts == 0,
        "coherent TKPS with stale legacy fields uses exact references and retains EXP and partial-minute timing");

  auto previewClock = [](uint32_t time) { return SaveAuthority{}.replay({paired.provenance, time}).clock; };
  auto less = previewClock(ANCHOR + 119), threshold = previewClock(ANCHOR + 120);
  auto capped = previewClock(ANCHOR + 21 * 86400);
  check(less && !less->minutes && threshold && threshold->minutes == 2 && capped && capped->minutes == 14 * 1440 &&
        !previewClock(0) && !previewClock(ANCHOR - 1), "clock plan enforces two minutes, fourteen days and verified RTC");

  next.lifecycle.seenEpoch = paired.verifiedRtcEpoch;
  next.pokemon->care->ageMinutes += r.clock ? r.clock->minutes : 0;
  need(store.stageChange(owners, next).status == Status::Prepared);
  need(store.replay(paired).authority.status == Status::Committed);
  check(previewClock(paired.verifiedRtcEpoch) && !previewClock(paired.verifiedRtcEpoch)->minutes,
        "a later atomic checkpoint of progression and anchor consumes the interval once");

  restoreToBlankFixture(coherent);
  for (bool missing : {false, true}) {
    auto key = POKEMON_CHECKPOINT_KEY_B;
    if (missing) nvs().erase(key);
    else nvs()[key][50] ^= 1;
    reboot();
    check(committedMon(SaveAuthority{}.replay(paired)) && nvsFaults().blobWriteAttempts == 1 && backup() == coherent,
          missing ? "missing committed Pokémon reference repairs from its exact intent" :
                    "corrupt committed Pokémon reference repairs from its exact intent");
  }

  const auto expected = nvs();
  nvs().erase(SAVE_AUTHORITY_KEY_A);
  const auto attempts = nvsFaults().blobWriteAttempts;
  const auto missingIntent = SaveAuthority{}.replay(paired);
  check(committedMon(missingIntent) && !missingIntent.clock && nvsFaults().blobWriteAttempts == attempts,
        "an exact commit without anchor lineage returns its state without guessing elapsed time");
  nvs() = expected;
  nvs()[POKEMON_CHECKPOINT_KEY_B][50] ^= 1;
  nvs().erase(SAVE_AUTHORITY_KEY_A);
  const auto damaged = nvs();
  check(!SaveAuthority{}.replay(paired).state && nvs() == damaged,
        "damaged reference without its matching repair intent preserves evidence");
  nvs() = expected;
  auto competing = nvs().at(POKEMON_CHECKPOINT_KEY_B);
  put32(competing.data() + 16, 9);
  put32(competing.data() + 12, recordCrc(competing.data(), competing.size()));
  nvs()[POKEMON_CHECKPOINT_KEY_A] = competing;
  const auto conflict = nvs();
  check(SaveAuthority{}.replay(paired).authority.status == Status::ReferenceMismatch && nvs() == conflict,
        "valid competing generations never select or rewrite a Pokémon by recency");
}

static void ordinaryChanges() {
  Fixture card;
  legacy(false, LIVE_ID);
  SaveAuthority store;
  const auto original = store.convertLegacy(paired, nullptr);
  need(committedMon(original));
  const auto initial = nvs();
  SaveState next = *original.state;
  next.player.totalMedals = 60;
  next.pokemon->care->ageMinutes = 766;
  const OwnershipProbe owners{inspectSavedOwnership};
  nvsFaults().shortBlobWrites[SAVE_AUTHORITY_KEY_A] = 11;
  check(store.stageChange(owners, next).status == Status::PersistenceFailed, "failed intent write reports its durable boundary");
  reboot();
  check(committedMon(SaveAuthority{}.replay(paired)) && nvsFaults().blobWriteAttempts == 0,
        "a torn new intent with untouched members leaves the previous authority selected");

  bool ok = true;
  for (const char *key : {PLAYER_CHECKPOINT_KEY_B, POKEMON_CHECKPOINT_KEY_B, SAVE_AUTHORITY_KEY_B}) {
    nvs() = initial;
    reboot();
    SaveAuthority authority;
    need(collection.inspectBootStorage() == COLLECTION_OK);
    need(authority.stageChange(owners, next).status == Status::Prepared);
    nvsFaults().shortBlobWrites[key] = 11;
    ok &= authority.replay(paired).authority.status == Status::PersistenceFailed;
    reboot();
    const auto replayed = SaveAuthority{}.replay(paired);
    ok &= replayed.state && replayed.state->player.totalMedals == 60 && replayed.state->pokemon &&
          replayed.state->pokemon->care->ageMinutes == 766 && replayed.state->pokemon->care->battleExp == 687;
  }
  check(ok, "ordinary replay repairs an interrupted player, Pokémon, or final authority write");

  nvs() = initial;
  reboot();
  need(collection.inspectBootStorage() == COLLECTION_OK);
  SaveState onlyPlayer = *original.state;
  ++onlyPlayer.player.totalMedals;
  need(SaveAuthority{}.stageChange(owners, onlyPlayer).status == Status::Prepared);
  nvs()[POKEMON_CHECKPOINT_KEY_A][50] ^= 1;
  const auto reconstructed = SaveAuthority{}.replay(paired);
  check(committedMon(reconstructed) && reconstructed.state->player.totalMedals == onlyPlayer.player.totalMedals &&
        nvs().at(POKEMON_CHECKPOINT_KEY_A) == initial.at(POKEMON_CHECKPOINT_KEY_A),
        "an outstanding intent can reconstruct an unchanged predecessor member byte for byte");

  nvs() = initial;
  need(collection.inspectBootStorage() == COLLECTION_OK);
  need(SaveAuthority{}.stageChange(owners, next).status == Status::Prepared);
  auto alien = nvs().at(PLAYER_CHECKPOINT_KEY_A);
  put32(alien.data() + 16, 2);
  put32(alien.data() + 12, recordCrc(alien.data(), alien.size()));
  nvs()[PLAYER_CHECKPOINT_KEY_B] = alien;
  const auto conflicted = nvs();
  check(SaveAuthority{}.replay(paired).authority.status == Status::ReferenceMismatch && nvs() == conflicted,
        "prepared replay refuses a valid differing payload even at the planned generation");
}

static void preparedHatchAndFrozenClock() {
  const OwnershipProbe owners{inspectSavedOwnership};
  {
    Fixture card;
    need(collection.inspectBootStorage() == COLLECTION_OK);
    SaveState egg;
    egg.lifecycle.eggTarget = 133;
    egg.lifecycle.eggAge = 2;
    egg.lifecycle.eggShiny = true;
    egg.lifecycle.eggTickMs = 44999;
    egg.lifecycle.seenEpoch = ANCHOR;
    SaveAuthority authority;
    need(authority.stageInitial(owners, egg).status == Status::Prepared);
    const auto waiting = authority.replay(paired);
    check(waiting.state && !waiting.state->pokemon && waiting.state->lifecycle.eggAge == 2 &&
          waiting.clock && waiting.clock->minutes == 4,
          "replay returns an egg and a clock plan without applying offline hatching");

    SaveState next;
    next.lifecycle.kind = ActiveKind::Pokemon;
    next.lifecycle.seenEpoch = paired.verifiedRtcEpoch;
    auto &p = next.pokemon.emplace();
    p.dex = 133; p.id = LIVE_ID; p.shiny = true;
    p.care.emplace().ageMinutes = 2;
    next.player.dex[132 / 8] = next.player.shinyDex[132 / 8] = 1 << (132 % 8);
    need(authority.stageChange(owners, next).status == Status::Prepared);
    need(recordWrites(3, [&] { authority.replay(paired); }));
    reboot();
    const auto replayed = SaveAuthority{}.replay(paired);
    check(replayed.state && replayed.state->pokemon && replayed.state->pokemon->id == LIVE_ID &&
          replayed.state->pokemon->shiny && replayed.state->player.shinyDex[132 / 8] == (1 << (132 % 8)) &&
          replayed.clock && !replayed.clock->minutes,
          "an explicitly staged hatch commits its fixed ID, roll, Dex entry and new anchor once");
  }
  {
    Fixture card;
    legacy(false, LIVE_ID);
    nvs()["froz"] = {1};
    SaveAuthority authority;
    const auto migrated = authority.convertLegacy(paired, nullptr);
    need(committedMon(migrated));
    SaveState next = *migrated.state;
    next.lifecycle.anchorUncertain = false;
    next.pokemon->care->activeTickMs = 12345;
    need(authority.stageChange(owners, next).status == Status::Prepared);
    const auto frozen = authority.replay(paired);
    check(committedMon(frozen) && frozen.state->lifecycle.frozen && frozen.clock &&
          !frozen.clock->minutes && frozen.clock->activeTickMs == 12345,
          "frozen individual never accrues offline progression or loses EXP or partial time");
  }
}

static void blockedEvidence() {
  {
    Fixture card;
    legacy(false, LIVE_ID);
    const NvsStore original = nvs();
    sdReady = false;
    check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::OwnershipUnknown && nvs() == original,
          "missing SD cannot prove an active identity is absent");
    sdReady = true;
    recordFile(LIVE_ID, profile(LIVE_ID, mon(25)));
    check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::OwnershipConflict && nvs() == original,
          "valid but contradictory active and Collection records block conversion");
    const auto live = path(LIVE_ID);
    SimSd::failOpen = live.c_str();
    check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::OwnershipUnknown && nvs() == original,
          "inaccessible SD record is never interpreted as absence");
  }
  {
    Fixture card;
    seedTransfer(TRANSFER_EXCHANGE);
    const Bytes interrupted = backup();
    restoreToBlankFixture(interrupted);
    const NvsStore original = nvs();
    recordFile(SD_ID, profile(SD_ID, mon(1)));
    check(SaveAuthority{}.replay({}).authority.status == Status::ProvenanceUnknown && nvs() == original &&
          SimSd::writeAttempts == 0, "unpaired TKPS and wrong SD leave all transfer artifacts untouched");
    check(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipConflict && nvs() == original &&
          SimSd::writeAttempts == 0, "same SD identity with different payload blocks even when pairing is asserted");
  }
  {
    Fixture card;
    seedTransfer(TRANSFER_WITHDRAW);
    nvs()["fare"] = profile(PARTY_ID, mon());
    const auto both = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::TransferPending && nvs() == both &&
          SimSd::writeAttempts == 0, "two legacy journals with no shared order block replay");
    nvs().erase("fare");
    nvs()["liveid"] = Bytes(8, 0);
    put64(nvs()["liveid"].data(), SD_ID);
    nvs()["liveorg"] = {2}; nvs()["dexn"] = {133, 0}; nvs()["stpk"] = {0};
    const auto activeConflict = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipConflict && nvs() == activeConflict &&
          SimSd::writeAttempts == 0, "an older transfer cannot consume an active ID");
  }
  {
    Fixture card;
    seedTransfer(TRANSFER_WITHDRAW);
    auto transfer = nvs().extract("xfer");
    SaveAuthority authority;
    auto egg = authority.convertLegacy(paired, nullptr);
    need(egg.state && !egg.state->pokemon);
    ++egg.state->player.totalMedals;
    need(authority.stageChange({inspectSavedOwnership}, *egg.state).status == Status::Prepared);
    nvs().insert(std::move(transfer));
    const auto before = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::TransferPending && nvs() == before &&
          SimSd::writeAttempts == 0, "TPT1 and an outstanding TPSA intent block without cross-journal order");
  }
  {
    Fixture card;
    seedTransfer(TRANSFER_WITHDRAW);
    PokemonSnapshot newer;
    newer.id = SD_ID; newer.dex = 25;
    newer.care.emplace().battleExp = 687;
    Bytes bytes(POKEMON_SNAPSHOT_BYTES);
    need(snapshotEncode(newer, bytes.data(), bytes.size()) == SnapshotStatus::Ok);
    recordFile(SD_ID, bytes);
    const auto before = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipConflict && nvs() == before &&
          readFile(SD_ID) == bytes && SimSd::writeAttempts == 0,
          "TPT1 cannot consume a complete v2 snapshot through its legacy profile");
  }
  {
    Fixture card;
    legacy(true);
    nvs()["fare"] = profile(PARTY_ID, mon());
    const auto before = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::FarewellPending && nvs() == before &&
          SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::FarewellPending &&
          SimSd::writeAttempts == 0, "legacy scalar egg and fare cannot prove a completed handover");
  }
  {
    Fixture card;
    seedHandover(Ending::Farewell, true);
    nvs()["fare"] = profile(LIVE_ID, mon(25));
    const auto before = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::FarewellPending && nvs() == before &&
          SimSd::writeAttempts == 0, "a mismatching farewell journal cannot authorize an egg or change ownership");
  }
  {
    Fixture card;
    seedHandover(Ending::Release, false);
    const OwnershipProbe owners{inspectSavedOwnership};
    need(collection.inspectBootStorage() == COLLECTION_OK);
    SaveAuthority authority;
    need(authority.resume(owners).status == Status::HandoverPending);
    SaveState outgoing;
    need(authority.inspect(owners, outgoing).status == Status::HandoverPending);
    --outgoing.pokemon->care->fullness;
    Bytes conflict(POKEMON_SNAPSHOT_BYTES);
    need(snapshotEncode(*outgoing.pokemon, conflict.data(), conflict.size()) == SnapshotStatus::Ok);
    recordFile(LIVE_ID, conflict);
    const auto original = nvs();
    check(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipConflict && nvs() == original &&
          readFile(LIVE_ID) == conflict && SimSd::writeAttempts == 0,
          "a v2 handover owner with a matching banked profile and different care data blocks replay");
  }
  {
    Fixture card;
    seedTransfer(TRANSFER_WITHDRAW);
    const auto original = nvs();
    sdReady = false;
    check(SaveAuthority{}.replay(paired).authority.status == Status::TransferPending && nvs() == original &&
          SimSd::writeAttempts == 0, "unmounted SD keeps TPT1 pending and leaves Party alone");
  }
  {
    Fixture card;
    legacy(false, LIVE_ID);
    nvs()["rtpn"] = {1};
    const auto retiring = nvs();
    check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::LegacyInvalid && nvs() == retiring,
          "legacy retirement without a durable ceremony outcome blocks conversion");
    nvs().erase("rtpn");
    nvs()[PLAYER_CHECKPOINT_KEY_B] = {1};
    const auto orphan = nvs();
    check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::OrphanCheckpoints && nvs() == orphan,
          "even a damaged orphan checkpoint disproves first-time conversion eligibility");
  }
}

static void looseArtifacts() {
  Fixture card;
  legacy(false, LIVE_ID);
  const auto prior = profile(SD_ID, mon(25)), candidate = profile(SD_ID, mon(25, 50));
  recordFile(SD_ID, prior, ".bak");
  recordFile(SD_ID, candidate, ".new");
  check(SaveAuthority{}.convertLegacy(paired, nullptr).authority.status == Status::StorageRecoveryRequired &&
        readFile(SD_ID, ".bak") == prior && readFile(SD_ID, ".new") == candidate,
        "conversion preserves original SD update artifacts");
  const auto fresh = path(SD_ID, ".new");
  SimSd::failRemove = fresh.c_str();
  auto r = SaveAuthority{}.replay(paired);
  check(!r.state && readFile(SD_ID) == prior && readFile(SD_ID, ".new") == candidate,
        "interrupted SD update cleanup verifies and retains the committed predecessor");
  reboot();
  r = SaveAuthority{}.replay(paired);
  check(r.authority.status == Status::Legacy && readFile(SD_ID) == prior && readFile(SD_ID, ".new").empty(),
        "SD rollback cleanup converges without migrating legacy gameplay");

  recordFile(PARTY_ID, profile(PARTY_ID, mon()), ".del");
  need(recordWrites(1, [] { SaveAuthority{}.replay(paired); }));
  reboot();
  check(SaveAuthority{}.replay(paired).authority.status == Status::Legacy &&
        readFile(PARTY_ID) == profile(PARTY_ID, mon()), "standalone interrupted deletion restores its sole verified copy");
  recordFile(SD_ID + 1, profile(SD_ID + 1, mon()), ".new");
  const auto before = nvs();
  check(SaveAuthority{}.replay(paired).authority.status == Status::StorageRecoveryRequired &&
        nvs() == before && !readFile(SD_ID + 1, ".new").empty(), "unowned lone candidate is preserved for reconciliation");
}

int main() {
  migration();
  transferCuts();
  handoverCuts();
  backupsAndClock();
  ordinaryChanges();
  preparedHatchAndFrozenClock();
  blockedEvidence();
  looseArtifacts();
  return failures ? 1 : 0;
}
