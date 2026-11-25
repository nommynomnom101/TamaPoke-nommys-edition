#include "collection.h"
#include "pokemon_checkpoint.h"
#include "pokemon_record_wire.h"
#include "save_authority.h"
#include "transfer.h"
#include <SD_MMC.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

uint32_t g_seed = 713;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
bool sdReady = true, sdBackupActive = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}

using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;
static constexpr uint64_t LEGACY_ID = 0x0123456789abcdefULL;
static constexpr uint64_t COMPLETE_ID = 0xfedcba9876543210ULL;
static int failures = 0;

static void check(bool ok, const char *message) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", message);
  if (!ok) failures++;
}

static std::string path(uint64_t id, const char *suffix = ".pkm") {
  char out[48];
  snprintf(out, sizeof(out), "/collection/%016llx%s", (unsigned long long)id, suffix);
  return out;
}

static Bytes readFixture(uint64_t id, const char *suffix = ".pkm") {
  std::ifstream file(SimSd::root + path(id, suffix), std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

static void putFixture(uint64_t id, const Bytes &bytes, const char *suffix = ".pkm") {
  std::ofstream file(SimSd::root + path(id, suffix), std::ios::binary | std::ios::trunc);
  file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  if (!file) std::abort();
}

static bool exists(uint64_t id, const char *suffix = ".pkm") {
  return fs::exists(SimSd::root + path(id, suffix));
}

struct Card {
  Card() {
    auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    SimSd::root = "phase1b-sd-" + std::to_string(tick);
    if (!fs::create_directory(SimSd::root) || !fs::create_directory(SimSd::root + "/collection"))
      std::abort();
  }
  ~Card() {
    SimSd::failOpen = SimSd::shortRead = SimSd::failRename = SimSd::failRemove = nullptr;
    SimSd::failDirectoryRead = false;
    SimSd::bytesRequested = 0;
    fs::remove_all(SimSd::root);
    SimSd::root.clear();
  }
};

static PartyMon banked() {
  PartyMon mon;
  mon.dex = 133;
  mon.level = 42;
  mon.medals = 15;
  mon.moves[0] = 1;
  return mon;
}

static Bytes legacyBytes(uint64_t id = LEGACY_ID, uint16_t level = 42) {
  CollectionRecord record{id, COLLECTION_RAISED, banked()};
  record.mon.level = level;
  Bytes bytes(COLLECTION_RECORD_BYTES);
  if (collectionEncode(record, bytes.data()) != COLLECTION_OK) std::abort();
  return bytes;
}

static Bytes snapshotBytes(uint64_t id = COMPLETE_ID, uint32_t age = 3123) {
  PokemonSnapshot snapshot;
  snapshot.id = id;
  snapshot.origin = SnapshotOrigin::Caught;
  snapshot.dex = 133;
  snapshot.medals = 923;
  snapshot.shiny = true;
  snapshot.ivAtk = 29; snapshot.ivDef = 22; snapshot.ivSpe = 17; snapshot.ivHp = 31;
  snapshot.trAtk = 90; snapshot.trDef = 51; snapshot.trSpe = 4;
  memcpy(snapshot.nick, "JOJO", sizeof("JOJO"));
  snapshot.moves[0] = 1; snapshot.moves[1] = 2; snapshot.moves[2] = 6; snapshot.moves[3] = 7;
  auto &care = snapshot.care.emplace();
  care.ageMinutes = age; care.battleExp = 688; care.farewellDeclinedAge = 6200;
  care.bondAccountingDay = 20319; care.activeTickMs = 59999;
  care.fullness = 19; care.joy = 63; care.energy = 11; care.hygiene = 51; care.weight = 31;
  care.poops = 3; care.bond = 88; care.berryKnown = care.sleeping = true; care.sleepMode = 2;
  care.careMistakes = 26; care.mistakeCooldown = 59; care.neglectTicks = 2;
  care.goodTicks = 58; care.bondToday = 23;
  care.evoPenalty = 12; care.evoDeclinedLv = 21; care.lastLearnLevel = 52;
  care.learnQCount = 2; care.learnQueue[0] = 23; care.learnQueue[1] = 31;
  Bytes bytes(POKEMON_SNAPSHOT_BYTES);
  if (snapshotEncode(snapshot, bytes.data(), bytes.size()) != SnapshotStatus::Ok) std::abort();
  return bytes;
}

static void recalculateCrc(Bytes &bytes) {
  using namespace PokemonRecordWire;
  put32(bytes.data() + 12, recordCrc(bytes.data(), bytes.size()));
}

static void mixedCollection() {
  Card card;
  Bytes legacy = legacyBytes(), complete = snapshotBytes(), encoded(POKEMON_SNAPSHOT_BYTES);
  putFixture(LEGACY_ID, legacy);
  putFixture(COMPLETE_ID, complete);
  check(collection.begin() == COLLECTION_OK, "begin accepts live v1 and v2 together");
  PokemonSnapshot first, second;
  check(collection.readSnapshot(LEGACY_ID, first) == COLLECTION_OK && first.id == LEGACY_ID &&
        first.legacyLevel == 42 && !first.care && first.origin == SnapshotOrigin::Raised,
        "SD v1 read carries the banked level and explicitly absent history");
  check(collection.readSnapshot(COMPLETE_ID, second) == COLLECTION_OK &&
        snapshotEncode(second, encoded.data(), encoded.size()) == SnapshotStatus::Ok &&
        encoded == complete, "SD v2 read preserves every encoded field");
  PokemonSnapshot page[2];
  uint16_t count;
  bool more;
  check(collection.listSnapshots(0, 1, page, count, more) == COLLECTION_OK && count == 1 && more,
        "mixed list has another matching record after one item");
  uint64_t firstId = page[0].id;
  check(collection.listSnapshots(1, 1, page, count, more) == COLLECTION_OK && count == 1 &&
        !more && page[0].id != firstId, "mixed list paginates by matching record");
  check(collection.listSnapshots(0, 2, page, count, more, SnapshotOrigin::Caught) == COLLECTION_OK &&
        count == 1 && !more && page[0].id == COMPLETE_ID && page[0].care &&
        collection.listSnapshots(0, 2, page, count, more, SnapshotOrigin::Raised) == COLLECTION_OK &&
        count == 1 && !more && page[0].id == LEGACY_ID && !page[0].care, "origin filter covers both versions");
  check(collection.listSnapshots(2, 2, page, count, more) == COLLECTION_OK && !count && !more,
        "offset at end produces an empty page");
  CollectionRecord old[2];
  check(collection.list(0, 2, old, count, more) == COLLECTION_OK && count == 1 && !more &&
        old[0].id == LEGACY_ID && old[0].mon.level == 42 &&
        collection.list(0, 2, old, count, more, COLLECTION_CAUGHT) == COLLECTION_OK &&
        !count && !more, "legacy list has a separate v1-only pagination view");
  bool created = true;
  check(collection.read(COMPLETE_ID, old[0]) == COLLECTION_UNSUPPORTED_VERSION &&
        old[0].id == LEGACY_ID &&
        collection.ensure(COMPLETE_ID, COLLECTION_CAUGHT, banked(), created) == COLLECTION_UNSUPPORTED_VERSION &&
        !created && collection.update(COMPLETE_ID, COLLECTION_CAUGHT, banked()) == COLLECTION_UNSUPPORTED_VERSION &&
        collection.remove(COMPLETE_ID) == COLLECTION_UNSUPPORTED_VERSION &&
        readFixture(COMPLETE_ID) == complete && !exists(COMPLETE_ID, ".new") &&
        !exists(COMPLETE_ID, ".bak") && !exists(COMPLETE_ID, ".del") &&
        collection.status() == COLLECTION_OK, "legacy operations refuse v2 before changing any file");

  nvs().clear();
  party.begin();
  check(transfers.begin() == TRANSFER_NO_PENDING && transfers.withdraw(COMPLETE_ID, 0) == TRANSFER_RECORD_CONFLICT &&
        party.slots[0].empty() && !nvs().count("xfer"),
        "v2 withdrawal never creates a legacy journal");
  check(transfers.withdraw(LEGACY_ID, 0) == TRANSFER_OK && !exists(LEGACY_ID) &&
        transfers.exchange(COMPLETE_ID, 0) == TRANSFER_RECORD_CONFLICT &&
        !nvs().count("xfer") && party.slotForIdentity(LEGACY_ID) == 0 &&
        transfers.deposit(0) == TRANSFER_OK && readFixture(LEGACY_ID) == legacy &&
        readFixture(COMPLETE_ID) == complete, "real SD v1 ownership transfers still work beside v2");

  uint64_t added = 0;
  check(collection.add(COLLECTION_CAUGHT, banked(), added) == COLLECTION_OK && added &&
        readFixture(added).size() == COLLECTION_RECORD_BYTES &&
        collection.update(LEGACY_ID, COLLECTION_RAISED, banked()) == COLLECTION_OK &&
        readFixture(LEGACY_ID) == legacy && readFixture(COMPLETE_ID) == complete,
        "normal writes still produce exact v1 bytes");
}

static void readFailures() {
  Card card;
  check(collection.begin() == COLLECTION_OK, "empty SD is writable");
  PokemonSnapshot out;
  out.id = 77;
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_NOT_FOUND && out.id == 77,
        "confirmed absence leaves output unchanged");
  check(collection.readSnapshot(0, out) == COLLECTION_INVALID_ARGUMENT, "zero lookup ID is invalid");
  Bytes bytes = snapshotBytes();
  bytes[8] = 0xff;
  bytes[10] = 0xff;
  putFixture(COMPLETE_ID, bytes);
  SimSd::bytesRequested = 0;
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT && out.id == 77 &&
        SimSd::bytesRequested == PokemonRecordWire::HEADER_BYTES,
        "invalid declared length reads exactly one fixed header");
  bytes = snapshotBytes();
  bytes.back() ^= 1;
  putFixture(COMPLETE_ID, bytes);
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "bad CRC is corrupt");
  bytes = snapshotBytes();
  PokemonRecordWire::put64(bytes.data() + 16, 0);
  recalculateCrc(bytes);
  putFixture(COMPLETE_ID, bytes);
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "zero encoded ID is corrupt");
  bytes = snapshotBytes();
  bytes[24] = 3;
  recalculateCrc(bytes);
  putFixture(COMPLETE_ID, bytes);
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "bad origin is corrupt");
  putFixture(COMPLETE_ID, snapshotBytes(LEGACY_ID));
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "header ID must match filename");
  bytes = snapshotBytes();
  bytes.pop_back();
  putFixture(COMPLETE_ID, bytes);
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "short file is corrupt");
  bytes = snapshotBytes();
  bytes.push_back(0);
  putFixture(COMPLETE_ID, bytes);
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_CORRUPT, "trailing data is corrupt");
  putFixture(COMPLETE_ID, snapshotBytes());
  std::string name = path(COMPLETE_ID);
  SimSd::failOpen = name.c_str();
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_IO_ERROR && out.id == 77,
        "failed open of an existing record is an SD error");
  SimSd::failOpen = nullptr;
  SimSd::shortRead = name.c_str();
  SimSd::shortReadOffset = 0;
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_IO_ERROR, "short header read is an SD error");
  SimSd::shortReadOffset = PokemonRecordWire::HEADER_BYTES;
  check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_IO_ERROR, "short payload read is an SD error");
  SimSd::shortRead = nullptr;
  SimSd::failDirectoryRead = true;
  uint16_t count;
  bool more;
  check(collection.listSnapshots(0, 1, &out, count, more) == COLLECTION_IO_ERROR && !count && !more &&
        collection.begin() == COLLECTION_IO_ERROR, "directory errors are surfaced by list and recovery");
}

static void legacyJournalWithCompleteSource() {
  Card card;
  auto original = legacyBytes(COMPLETE_ID);
  auto complete = snapshotBytes();
  putFixture(COMPLETE_ID, original);
  nvs().clear();
  party.begin();
  check(collection.begin() == COLLECTION_OK && transfers.begin() == TRANSFER_NO_PENDING,
        "journal replay fixture starts clean");
  std::string live = path(COMPLETE_ID);
  SimSd::failRename = live.c_str();
  check(transfers.withdraw(COMPLETE_ID, 0) == TRANSFER_IO_ERROR && transfers.pending() &&
        nvs().count("xfer") && party.slotForIdentity(COMPLETE_ID) == 0 &&
        readFixture(COMPLETE_ID) == original, "failed SD removal leaves a retryable TPT1 journal");
  auto saved = nvs()["xfer"];
  auto savedParty = nvs().at("party"), savedMeta = nvs().at("pmeta");
  PokemonSnapshot active, restored;
  auto activeBytes = snapshotBytes(LEGACY_ID);
  if (snapshotDecode(activeBytes.data(), activeBytes.size(), active) != SnapshotStatus::Ok) std::abort();
  PokemonCheckpointStore checkpoints;
  check(checkpoints.write(active).status == CheckpointStatus::Ok &&
        checkpoints.load(restored).status == CheckpointStatus::Ok && restored.id == active.id &&
        nvs().at("xfer") == saved && nvs().at("party") == savedParty && nvs().at("pmeta") == savedMeta &&
        readFixture(COMPLETE_ID) == original && !exists(LEGACY_ID),
        "checkpoint I/O leaves the real TPT1 journal, party, TPI1 metadata and simulated SD untouched");
  auto checkpointBytes = nvs().at(POKEMON_CHECKPOINT_KEY_A);
  SimSd::failRename = nullptr;
  putFixture(COMPLETE_ID, complete);
  check(collection.begin() == COLLECTION_OK && transfers.recover() == TRANSFER_RECORD_CONFLICT &&
        nvs()["xfer"] == saved && readFixture(COMPLETE_ID) == complete &&
        party.slotForIdentity(COMPLETE_ID) == 0, "legacy journal preserves both owners on a v2 conflict");
  putFixture(COMPLETE_ID, original);
  check(transfers.recover() == TRANSFER_OK && !nvs().count("xfer") && !exists(COMPLETE_ID),
        "replay finishes after the exact legacy source is restored");
  check(nvs().at(POKEMON_CHECKPOINT_KEY_A) == checkpointBytes,
        "TPT1 replay leaves checkpoint bytes untouched");
}

static void legacyRecovery() {
  Card card;
  auto original = legacyBytes(), updated = legacyBytes(LEGACY_ID, 58);
  putFixture(LEGACY_ID, updated, ".new");
  check(collection.begin() == COLLECTION_OK && !exists(LEGACY_ID, ".new") && !exists(LEGACY_ID),
        "lone legacy candidate rolls back after interrupted add");
  putFixture(LEGACY_ID, original);
  putFixture(LEGACY_ID, updated, ".new");
  check(collection.begin() == COLLECTION_OK && readFixture(LEGACY_ID) == original &&
        !exists(LEGACY_ID, ".new"), "legacy live wins before backup rename");
  fs::rename(SimSd::root + path(LEGACY_ID), SimSd::root + path(LEGACY_ID, ".bak"));
  putFixture(LEGACY_ID, updated, ".new");
  check(collection.begin() == COLLECTION_OK && readFixture(LEGACY_ID) == original &&
        !exists(LEGACY_ID, ".new") && !exists(LEGACY_ID, ".bak"), "update rolls back after backup rename");
  putFixture(LEGACY_ID, original, ".bak");
  putFixture(LEGACY_ID, updated);
  check(collection.begin() == COLLECTION_OK && readFixture(LEGACY_ID) == updated &&
        !exists(LEGACY_ID, ".bak"), "legacy final wins after promotion");
  auto torn = updated;
  torn.resize(17); // recognizable v1, incomplete frame
  putFixture(LEGACY_ID, torn);
  putFixture(LEGACY_ID, original, ".bak");
  check(collection.begin() == COLLECTION_OK && readFixture(LEGACY_ID) == original,
        "verified v1 backup replaces a torn v1 live record");
  fs::rename(SimSd::root + path(LEGACY_ID), SimSd::root + path(LEGACY_ID, ".del"));
  check(collection.begin() == COLLECTION_OK && readFixture(LEGACY_ID) == original &&
        !exists(LEGACY_ID, ".del"), "interrupted delete restores the legacy owner");
  putFixture(LEGACY_ID, legacyBytes(COMPLETE_ID), ".bak");
  check(collection.begin() == COLLECTION_CORRUPT && readFixture(LEGACY_ID) == original &&
        readFixture(LEGACY_ID, ".bak") == legacyBytes(COMPLETE_ID),
        "misaddressed but valid artifact is retained for reconciliation");
}

static void snapshotRecovery() {
  const auto full = snapshotBytes(), different = snapshotBytes(COMPLETE_ID, 123);
  const auto old = legacyBytes(COMPLETE_ID);
  for (const char *suffix : {".bak", ".del"}) {
    Card card;
    putFixture(COMPLETE_ID, full, suffix);
    std::string name = path(COMPLETE_ID, suffix);
    SimSd::failRename = name.c_str();
    check(collection.begin() == COLLECTION_IO_ERROR && readFixture(COMPLETE_ID, suffix) == full &&
          !exists(COMPLETE_ID), "failed recovery rename preserves the full prior copy");
    SimSd::failRename = nullptr;
    check(collection.begin() == COLLECTION_OK && readFixture(COMPLETE_ID) == full &&
          !exists(COMPLETE_ID, suffix), "unambiguous complete prior copy is restored byte for byte");
    putFixture(COMPLETE_ID, full, suffix);
    check(collection.begin() == COLLECTION_OK && readFixture(COMPLETE_ID) == full &&
          !exists(COMPLETE_ID, suffix), "a byte-identical complete artifact is safely redundant");
  }
  {
    Card card;
    putFixture(COMPLETE_ID, full, ".new");
    PokemonSnapshot snapshot;
    check(collection.begin() == COLLECTION_UNHEALTHY &&
          collection.readSnapshot(COMPLETE_ID, snapshot) == COLLECTION_UNHEALTHY &&
          readFixture(COMPLETE_ID, ".new") == full && !exists(COMPLETE_ID),
          "lone complete candidate remains pending and cannot masquerade as absence");
  }
  for (const char *suffix : {".new", ".bak", ".del"}) {
    Card card;
    putFixture(COMPLETE_ID, old);
    putFixture(COMPLETE_ID, full, suffix);
    check(collection.begin() == COLLECTION_UNHEALTHY &&
          collection.remove(COMPLETE_ID) == COLLECTION_UNHEALTHY &&
          readFixture(COMPLETE_ID) == old && readFixture(COMPLETE_ID, suffix) == full,
          "older live record cannot supersede a differing complete artifact");
  }
  {
    Card card;
    putFixture(COMPLETE_ID, full, ".bak");
    putFixture(COMPLETE_ID, different, ".new");
    check(collection.begin() == COLLECTION_UNHEALTHY && !exists(COMPLETE_ID) &&
          readFixture(COMPLETE_ID, ".bak") == full && readFixture(COMPLETE_ID, ".new") == different,
          "competing complete snapshots are both retained");
    putFixture(COMPLETE_ID, different);
    check(collection.begin() == COLLECTION_UNHEALTHY && readFixture(COMPLETE_ID) == different &&
          readFixture(COMPLETE_ID, ".bak") == full, "a different complete live copy does not erase its backup");
  }
  {
    Card card;
    putFixture(COMPLETE_ID, old);
    check(collection.begin() == COLLECTION_OK, "initial v1 record passes recovery");
    putFixture(COMPLETE_ID, full, ".new");
    check(collection.update(COMPLETE_ID, COLLECTION_RAISED, banked()) == COLLECTION_UNHEALTHY &&
          readFixture(COMPLETE_ID) == old && readFixture(COMPLETE_ID, ".new") == full,
          "an artifact discovered after startup also blocks mutation");
  }
  {
    Card card;
    putFixture(COMPLETE_ID, full);
    putFixture(COMPLETE_ID, full, ".bak");
    std::string name = path(COMPLETE_ID, ".bak");
    SimSd::failRemove = name.c_str();
    check(collection.begin() == COLLECTION_IO_ERROR && readFixture(COMPLETE_ID) == full &&
          readFixture(COMPLETE_ID, ".bak") == full, "failed duplicate cleanup preserves both copies");
  }
}

static void futureVersions() {
  auto unknown = snapshotBytes(COMPLETE_ID);
  unknown[4] = 3;
  recalculateCrc(unknown);
  for (const char *suffix : {".pkm", ".bak", ".new", ".del"}) {
    Card card;
    auto legacy = legacyBytes(COMPLETE_ID);
    if (strcmp(suffix, ".pkm")) putFixture(COMPLETE_ID, legacy);
    putFixture(COMPLETE_ID, unknown, suffix);
    check(collection.begin() == COLLECTION_UNSUPPORTED_VERSION &&
          collection.update(COMPLETE_ID, COLLECTION_RAISED, banked()) == COLLECTION_UNSUPPORTED_VERSION &&
          readFixture(COMPLETE_ID, suffix) == unknown,
          "unknown versions quarantine the store and keep future bytes intact");
    if (strcmp(suffix, ".pkm")) {
      check(readFixture(COMPLETE_ID) == legacy, "the accompanying v1 record is also preserved");
    } else {
      PokemonSnapshot out;
      uint16_t count;
      bool more;
      check(collection.readSnapshot(COMPLETE_ID, out) == COLLECTION_UNSUPPORTED_VERSION &&
            collection.listSnapshots(0, 1, &out, count, more) == COLLECTION_UNSUPPORTED_VERSION &&
            !count && !more, "snapshot reads and listing surface unknown versions");
    }
  }
  {
    Card card;
    auto legacy = legacyBytes(COMPLETE_ID);
    putFixture(COMPLETE_ID, legacy);
    putFixture(COMPLETE_ID, {});
    putFixture(COMPLETE_ID, legacy, ".bak");
    check(collection.begin() == COLLECTION_CORRUPT && exists(COMPLETE_ID) &&
          readFixture(COMPLETE_ID, ".bak") == legacy, "unidentifiable torn live and prior copy are preserved");
    unknown.resize(6);
    putFixture(COMPLETE_ID, unknown);
    check(collection.begin() == COLLECTION_UNSUPPORTED_VERSION && readFixture(COMPLETE_ID) == unknown &&
          readFixture(COMPLETE_ID, ".bak") == legacy, "torn future header is still protected");
  }
}

static void savedOwnership() {
  Card card;
  nvs().clear();
  nvsFaults().reset();
  check(collection.begin() == COLLECTION_OK &&
        inspectSavedOwnership(nullptr, 0).location == OwnerLocation::Absent,
        "read-only owner probe proves an empty fixture without creating party keys");
  check(nvs().empty(), "read-only ownership probe leaves NVS alone");

  const auto bytes = legacyBytes();
  putFixture(LEGACY_ID, bytes);
  auto evidence = inspectSavedOwnership(nullptr, LEGACY_ID);
  check(evidence.location == OwnerLocation::Collection && evidence.record.mon.level == 42,
        "owner probe verifies the SD profile by stable ID");
  putFixture(COMPLETE_ID, snapshotBytes());
  check(inspectSavedOwnership(nullptr, COMPLETE_ID).location == OwnerLocation::Collection,
        "mixed SD layout still detects a TPC1 v2 owner");
  party.begin();
  PartyMon mon = banked();
  PartyIdentity identity{LEGACY_ID, partyMonFingerprint(mon), COLLECTION_RAISED};
  if (!party.commitTransferSlot(0, mon, identity)) std::abort();
  check(inspectSavedOwnership(nullptr, LEGACY_ID).location == OwnerLocation::Duplicate,
        "the same stable identity in NVS and SD is an ownership conflict");
  fs::remove(SimSd::root + path(LEGACY_ID));
  evidence = inspectSavedOwnership(nullptr, LEGACY_ID);
  check(evidence.location == OwnerLocation::Party && evidence.record.id == LEGACY_ID,
        "owner probe checks the durable party and TPI1 evidence");
  nvs().at("pmeta")[8] ^= 1;
  check(inspectSavedOwnership(nullptr, LEGACY_ID).location == OwnerLocation::Unknown,
        "corrupt party identity evidence cannot prove the source absent");
  nvs().clear();
}

int main() {
  mixedCollection();
  readFailures();
  legacyJournalWithCompleteSource();
  legacyRecovery();
  snapshotRecovery();
  futureVersions();
  savedOwnership();
  return failures ? 1 : 0;
}
