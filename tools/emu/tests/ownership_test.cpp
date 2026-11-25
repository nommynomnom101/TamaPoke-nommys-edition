#include "ownership.h"
#include "pet.h"
#include "pokemon_record_wire.h"
#include "save.h"
#include "transfer.h"
#include <SD_MMC.h>
#include <filesystem>
#include <fstream>
#include <iterator>

uint32_t g_seed = 791;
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
constexpr uint32_t EPOCH = 1777777777;
constexpr RecoveryOptions paired{RecoveryProvenance::MatchedFixture, EPOCH};
constexpr uint64_t A = 0x123456780000000aULL, B = 0x123456780000000bULL, C = 0x123456780000000cULL;
static unsigned checks;
#define need(condition) do { if (!(condition)) { \
  fprintf(stderr, "FAIL at line %d: %s\n", __LINE__, #condition); std::exit(1); } \
  ++checks; } while (false)

static std::string path(uint64_t id, const char *suffix = ".pkm") {
  char buf[48];
  snprintf(buf, sizeof(buf), "/collection/%016llx%s", (unsigned long long)id, suffix);
  return buf;
}

static Bytes wire(const PokemonSnapshot &s) {
  Bytes bytes(POKEMON_SNAPSHOT_BYTES);
  need(snapshotEncode(s, bytes.data(), bytes.size()) == SnapshotStatus::Ok);
  return bytes;
}

static void putFile(uint64_t id, const Bytes &bytes, const char *suffix = ".pkm") {
  std::ofstream out(SimSd::root + path(id, suffix), std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  need(bool(out));
}

static Bytes getFile(uint64_t id, const char *suffix = ".pkm") {
  std::ifstream in(SimSd::root + path(id, suffix), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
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
  Fixture() {
    reboot();
    nvs().clear();
    static unsigned index;
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    root = "ownership-" + std::to_string(time) + "-" + std::to_string(++index);
    SimSd::root = root;
    need(fs::create_directory(root));
  }
  ~Fixture() {
    reboot();
    fs::remove_all(root);
    SimSd::root.clear();
  }
  void directory() { need(fs::create_directory(root + "/collection")); }
};

static PokemonSnapshot snapshot(uint64_t id, bool caught = false) {
  PokemonSnapshot s;
  s.id = id; s.origin = caught ? SnapshotOrigin::Caught : SnapshotOrigin::Raised;
  s.dex = caught ? 25 : 133; s.shiny = true; s.medals = 413;
  strcpy(s.nick, caught ? "Acorn" : "Orchid");
  s.ivAtk = 31; s.ivDef = 20; s.ivSpe = 16; s.ivHp = 9;
  s.trAtk = 40; s.trDef = 12; s.trSpe = 27;
  s.moves[0] = 1; s.moves[1] = 2; s.moves[2] = 3; s.moves[3] = 4;
  auto &c = s.care.emplace();
  c.ageMinutes = 8715; c.battleExp = 437; c.farewellDeclinedAge = 8097; c.bondAccountingDay = 20554;
  c.activeTickMs = 58339; c.fullness = 71; c.joy = 32; c.energy = 64; c.hygiene = 95;
  c.weight = 8; c.poops = 2; c.bond = 91; c.berryKnown = true;
  c.sleeping = true; c.sleepMode = 2; c.careMistakes = 9; c.mistakeCooldown = 20;
  c.neglectTicks = 19; c.goodTicks = 7; c.bondToday = 13; c.evoPenalty = 2;
  c.evoDeclinedLv = 97; c.lastLearnLevel = 96; c.learnQCount = 2;
  c.learnQueue[0] = 6; c.learnQueue[1] = 7;
  return s;
}

static LifecycleState egg(Ending ending = Ending::None) {
  LifecycleState life;
  life.eggTarget = 252;
  life.eggByRegion[3] = 252;
  life.eggByRegion[7] = 133;
  life.eggRegion = 3;
  life.eggAge = 1;
  life.eggTaps = 2;
  life.eggTickMs = 4211;
  life.eggShiny = true;
  life.inheritedBond = 43;
  life.lastEnd = ending;
  life.seenEpoch = EPOCH;
  return life;
}

static constexpr OwnershipProbe owners{inspectSavedOwnership};

static void initial(SaveAuthority &authority) {
  need(collection.inspectBootStorage() == COLLECTION_OK);
  SaveState state;
  state.lifecycle.kind = ActiveKind::Egg;
  state.lifecycle.eggTarget = 133;
  state.lifecycle.eggShiny = true;
  state.lifecycle.eggEvoPenalty = 2;
  state.lifecycle.seenEpoch = EPOCH;
  state.player.wildDueEpoch = EPOCH + 500;
  need(authority.stageInitial(owners, state).status == Status::Prepared);
  need(authority.resume(owners).status == Status::Committed);
  state.lifecycle = {};
  state.lifecycle.kind = ActiveKind::Pokemon;
  state.lifecycle.seenEpoch = EPOCH;
  state.pokemon = snapshot(A);
  state.player.dex[16] = state.player.shinyDex[16] = 16;
  need(authority.stageChange(owners, state).status == Status::Prepared);
  need(authority.resume(owners).status == Status::Committed);
}

static SaveState committed(SaveAuthority &authority) {
  SaveState state;
  const auto read = authority.inspect(owners, state, SaveAuthority::Inspection::Boot);
  need(read.status == Status::Committed && state.player.wildDueEpoch == EPOCH + 500);
  return state;
}

static void activeIs(SaveAuthority &authority, const PokemonSnapshot &expected) {
  const auto state = committed(authority);
  need(state.pokemon && wire(*state.pokemon) == wire(expected));
  Pet pet;
  need(pet.restoreSnapshot(*state.pokemon, 8000000, state.lifecycle.seenEpoch) == SnapshotStatus::Ok);
  PokemonSnapshot rebased;
  need(pet.captureSnapshot(8000000, rebased) == SnapshotStatus::Ok && wire(rebased) == wire(expected));
}

static void partyIs(uint8_t slot, const PokemonSnapshot &s) {
  PokemonSnapshot read;
  need(OwnershipTransactions::readParty(slot, read).committed() && wire(read) == wire(s));
  need(inspectSavedOwnership(nullptr, s.id).location == OwnerLocation::Party);
}

static void collectionIs(std::initializer_list<uint64_t> ids) {
  PokemonSnapshot visible[16];
  uint16_t count;
  bool more;
  need(OwnershipTransactions::listCollection(0, 16, visible, count, more).committed());
  need(count == ids.size() && !more);
  for (const auto id : ids) {
    unsigned matches = 0;
    for (uint16_t i = 0; i < count; ++i) matches += visible[i].id == id;
    need(matches == 1);
  }
}

static void checkEgg(SaveAuthority &authority, Ending ending) {
  const auto state = committed(authority);
  uint8_t actual[OwnershipWire::LIFECYCLE_BYTES], expected[sizeof(actual)];
  OwnershipWire::encodeLifecycle(state.lifecycle, actual);
  OwnershipWire::encodeLifecycle(egg(ending), expected);
  need(!state.pokemon && !memcmp(actual, expected, sizeof(actual)));
}

static void roundTrip() {
  Fixture card;
  SaveAuthority authority;
  initial(authority);
  card.directory();
  const auto b = snapshot(B, true), c = snapshot(C, true);
  const auto legacyProfile = checkpointBankedProfile(snapshot(71));
  Bytes legacy(COLLECTION_RECORD_BYTES);
  need(collectionEncode(legacyProfile, legacy.data()) == COLLECTION_OK);
  putFile(B, wire(b)); putFile(C, wire(c)); putFile(71, legacy);
  OwnershipTransactions ownership(authority);
  need(ownership.withdraw(B, 2, paired).committed());
  partyIs(2, b);
  collectionIs({C, 71});
  need(ownership.deposit(2, paired).committed());
  collectionIs({B, C, 71});
  need(ownership.withdraw(B, 2, paired).committed());
  need(ownership.exchange(C, 2, paired).committed());
  partyIs(2, c);
  collectionIs({B, 71});
  need(!ownership.withdraw(C, 3, paired).committed() && !ownership.exchange(C, 2, paired).committed());
  need(!ownership.withdraw(71, 3, paired).committed());
  need(getFile(B) == wire(b) && getFile(C) == wire(c) && getFile(71) == legacy);
  need(ownership.activate(C, 2, paired).committed());
  activeIs(authority, c);
  partyIs(2, snapshot(A));
  need(!fs::exists(card.root + path(C)));

  // Give the coordinator a clock weeks later and a new boot. Only the
  // incoming snapshot's active anchor changes. Its partial minute survives.
  reboot();
  SaveAuthority afterWeeks;
  constexpr RecoveryOptions weeks{RecoveryProvenance::MatchedFixture, EPOCH + 21 * 86400};
  need(OwnershipTransactions(afterWeeks).activate(A, 2, weeks).committed());
  activeIs(afterWeeks, snapshot(A));
  partyIs(2, c);
  const auto state = committed(afterWeeks);
  need(state.lifecycle.seenEpoch == weeks.verifiedRtcEpoch && planOffline(state, weeks.verifiedRtcEpoch).minutes == 0);
  need(OwnershipTransactions(afterWeeks).activate(B, OWNERSHIP_COLLECTION, weeks).committed());
  activeIs(afterWeeks, b);
  collectionIs({A, 71});
  need(getFile(A) == wire(snapshot(A)) && getFile(71) == legacy);
  need(OwnershipTransactions(afterWeeks).activate(A, OWNERSHIP_COLLECTION, paired).committed());
  auto backward = committed(afterWeeks);
  need(backward.lifecycle.anchorUncertain && backward.lifecycle.seenEpoch == weeks.verifiedRtcEpoch &&
       planOffline(backward, weeks.verifiedRtcEpoch + 600).minutes == 0);
  backward.pokemon->care->fullness--;
  need(afterWeeks.stageChange(owners, backward).status == Status::Prepared &&
       afterWeeks.resume(owners).status == Status::Committed);
  activeIs(afterWeeks, *backward.pokemon);
  puts("PASS storage round trips, active swaps, legacy v1 and frozen exact care");
}

static void captureAndEnding() {
  Fixture card;
  SaveAuthority authority;
  initial(authority);
  OwnershipTransactions own(authority);
  PartyMon wild = checkpointBankedProfile(snapshot(B, true)).mon;
  wild.level = 34;
  PokemonSnapshot caught;
  need(initializeCaptureSnapshot(B, wild, caught) == SnapshotStatus::Ok);
  need(caught.care->ageMinutes == 0 && caught.care->fullness == 80 &&
       caught.care->battleExp == 33 * BATTLE_EXP_PER_LEVEL && caught.origin == SnapshotOrigin::Caught);
  need(checkpointBankedProfile(caught).mon.level == wild.level);
  for (uint8_t i = 0; i < PARTY_SLOTS; ++i) {
    auto copy = caught;
    copy.id += i;
    need(own.storeCapture(copy, paired).committed());
    partyIs(i, copy);
  }
  PokemonSnapshot overflow = caught;
  overflow.id += PARTY_SLOTS;
  need(own.storeCapture(overflow, paired).committed());
  collectionIs({overflow.id});
  need(!own.storeCapture(overflow, paired).committed());
  need(!own.bankActive(0, egg(), paired).committed());
  need(own.deposit(0, paired).committed());
  const auto handoff = own.bankActive(0, egg(Ending::Farewell), paired, Ending::Farewell);
  if (!handoff.committed())
    fprintf(stderr, "Handoff status=%u sd=%u key=%s\n", (unsigned)handoff.status, (unsigned)handoff.sd,
            handoff.key ? handoff.key : "-");
  need(handoff.committed());
  partyIs(0, snapshot(A));
  checkEgg(authority, Ending::Farewell);
  const auto before = nvs();
  need(own.activate(A, 0, paired).status == Status::OwnershipConfirmationRequired && nvs() == before);
  checkEgg(authority, Ending::Farewell);
  puts("PASS capture party/overflow and atomic farewell with egg activation held");
}

struct Cut {};
static size_t cutAt;
static std::vector<std::pair<std::string, std::string>> boundaries;
static void observe(const char *op, const char *key) {
  boundaries.emplace_back(op, key);
  if (boundaries.size() == cutAt) throw Cut{};
}

template <typename Action> static void interrupt(size_t at, Action action) {
  cutAt = at;
  boundaries.clear();
  afterPersistentOperation = observe;
  bool cut = false;
  try { action(); } catch (const Cut &) { cut = true; }
  afterPersistentOperation = nullptr;
  need(cut == (at != 0));
}

static void powerCuts() {
  const OwnershipOperation operations[] = {OwnershipOperation::Deposit, OwnershipOperation::Withdraw,
    OwnershipOperation::Exchange, OwnershipOperation::BankActive, OwnershipOperation::Activate,
    OwnershipOperation::Capture, OwnershipOperation::EndActive};
  size_t total = 0;
  for (const auto operation : operations) {
    size_t count = 0;
    for (size_t cut = 0; cut <= count; ++cut) {
      Fixture card;
      SaveAuthority authority;
      initial(authority);
      OwnershipTransactions own(authority);
      const auto b = snapshot(B, true), c = snapshot(C, true);
      if (operation <= OwnershipOperation::Exchange || operation == OwnershipOperation::Activate) {
        card.directory();
        putFile(B, wire(b));
        putFile(C, wire(c));
        if (operation != OwnershipOperation::Withdraw) need(own.withdraw(B, 0, paired).committed());
      }
      interrupt(cut, [&] {
        OwnershipResult r;
        switch (operation) {
          case OwnershipOperation::Deposit: r = own.deposit(0, paired); break;
          case OwnershipOperation::Withdraw: r = own.withdraw(B, 0, paired); break;
          case OwnershipOperation::Exchange: r = own.exchange(C, 0, paired); break;
          case OwnershipOperation::BankActive: r = own.bankActive(0, egg(), paired); break;
          case OwnershipOperation::Activate: r = own.activate(B, 0, paired); break;
          case OwnershipOperation::Capture: r = own.storeCapture(b, paired); break;
          case OwnershipOperation::EndActive:
            r = own.bankActive(OWNERSHIP_COLLECTION, egg(Ending::Release), paired, Ending::Release); break;
        }
        need(r.committed());
      });
      if (!cut) { count = boundaries.size(); total += count; }
      reboot();
      SaveAuthority recovered;
      if (nvs().count(OWNERSHIP_JOURNAL_KEY)) {
        RecoveryOptions readOnly = paired;
        readOnly.scope = RecoveryScope::CheckpointsOnly;
        need(recovered.replay(readOnly).authority.status == Status::OwnershipPending);
        need(SimSd::writeAttempts == 0 && nvsFaults().writeOpens == 0);
      }
      const auto resumed = recovered.replay(paired);
      if (resumed.authority.status != Status::Committed)
        fprintf(stderr, "Replay op=%u cut=%zu status=%u sd=%u key=%s\n", (unsigned)operation, cut,
                (unsigned)resumed.authority.status, (unsigned)resumed.sd,
                resumed.authority.key ? resumed.authority.key : "-");
      need(resumed.authority.status == Status::Committed && resumed.state);
      need(!nvs().count(OWNERSHIP_JOURNAL_KEY));
      switch (operation) {
        case OwnershipOperation::Deposit: collectionIs({B, C}); activeIs(recovered, snapshot(A)); break;
        case OwnershipOperation::Withdraw: partyIs(0, b); collectionIs({C}); break;
        case OwnershipOperation::Exchange: partyIs(0, c); collectionIs({B}); break;
        case OwnershipOperation::BankActive: partyIs(0, snapshot(A)); checkEgg(recovered, Ending::None); break;
        case OwnershipOperation::Activate: partyIs(0, snapshot(A)); activeIs(recovered, b); collectionIs({C}); break;
        case OwnershipOperation::Capture: partyIs(0, b); activeIs(recovered, snapshot(A)); break;
        case OwnershipOperation::EndActive: collectionIs({A}); checkEgg(recovered, Ending::Release); break;
      }
      const auto image = nvs();
      reboot();
      need(SaveAuthority{}.replay(paired).authority.status == Status::Committed);
      need(nvs() == image && !SimSd::writeAttempts && !nvsFaults().writeOpens);
    }
  }
  printf("PASS %zu durability cuts across seven operations and idempotent second reboot\n", total);
}

static void negativeSd() {
  for (unsigned which = 0; which < 7; ++which) {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    card.directory();
    const auto b = snapshot(B, true);
    putFile(B, wire(b));
    OwnershipTransactions own(authority);
    need(own.withdraw(B, 0, paired).committed());
    const auto fresh = path(A, ".new"), source = path(B), deleted = path(B, ".del");
    if (which == 0) {
      SimSd::shortWrite = fresh.c_str();
      SimSd::failRemove = fresh.c_str();
    }
    if (which == 1) SimSd::failRename = fresh.c_str();
    if (which == 2) SimSd::shortRead = fresh.c_str();
    if (which == 3) SimSd::failRename = source.c_str();
    if (which == 4) SimSd::failRemove = deleted.c_str();
    if (which == 5) SimSd::failOpen = source.c_str();
    if (which == 6) SimSd::failOpen = fresh.c_str();
    need(!own.activate(B, 0, paired).committed());
    reboot();
    if (which == 5) {
      need(!nvs().count(OWNERSHIP_JOURNAL_KEY));
      activeIs(authority, snapshot(A));
      partyIs(0, b);
      continue;
    }
    need(nvs().count(OWNERSHIP_JOURNAL_KEY));
    if (which == 1) {
      // Exact .bak is also a valid recovery copy under the journal.
      fs::rename(card.root + fresh, card.root + path(A, ".bak"));
    }
    sdReady = false;
    const auto held = SaveAuthority{}.replay(paired);
    need(held.sd == COLLECTION_NOT_MOUNTED && !held.state &&
         !SimSd::writeAttempts && !nvsFaults().writeOpens);
    reboot();
    SaveAuthority recovered;
    need(recovered.replay(paired).authority.status == Status::Committed);
    partyIs(0, snapshot(A));
    activeIs(recovered, b);
    need(!fs::exists(card.root + source) && !fs::exists(card.root + deleted));
  }
  puts("PASS SD open, short write/readback, rename, remove, missing card and exact .bak repair");
}

static void negativeNvs() {
  const char *keys[] = {OWNERSHIP_JOURNAL_KEY, SAVE_AUTHORITY_KEY_A, POKEMON_CHECKPOINT_KEY_B,
                        SAVE_AUTHORITY_KEY_B, OWNERSHIP_ROSTER_KEY};
  for (const auto *key : keys) for (unsigned fault = 0; fault < 4; ++fault) {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    card.directory();
    const auto b = snapshot(B, true);
    putFile(B, wire(b));
    OwnershipTransactions own(authority);
    need(own.withdraw(B, 0, paired).committed());
    if (fault == 0) nvsFaults().failWrites.insert(key);
    if (fault == 1) nvsFaults().failBlobCommits.insert(key);
    if (fault == 2) nvsFaults().loseReadback.insert(key);
    if (fault == 3) nvsFaults().shortBlobWrites[key] = 11;
    need(!own.activate(B, 0, paired).committed());
    reboot();
    SaveAuthority recovered;
    const auto result = recovered.replay(paired);
    if (key == OWNERSHIP_JOURNAL_KEY && fault == 0) {
      need(result.authority.status == Status::Committed && !nvs().count(OWNERSHIP_JOURNAL_KEY));
      activeIs(recovered, snapshot(A));
      partyIs(0, b);
    } else if (fault == 3 && (key == OWNERSHIP_JOURNAL_KEY || key == OWNERSHIP_ROSTER_KEY)) {
      need(!result.state && nvs().count(OWNERSHIP_JOURNAL_KEY) && getFile(B) == wire(b));
      need(!SimSd::writeAttempts && !nvsFaults().writeOpens);
    } else {
      if (result.authority.status != Status::Committed)
        fprintf(stderr, "NVS %s fault=%u status=%u\n", key, fault, (unsigned)result.authority.status);
      need(result.authority.status == Status::Committed && !nvs().count(OWNERSHIP_JOURNAL_KEY));
      activeIs(recovered, b);
      partyIs(0, snapshot(A));
    }
  }
  {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    OwnershipTransactions own(authority);
    const auto original = nvs();
    for (const char *legacyKey : {"party", "pmeta"}) {
      nvsFaults().failReads.insert(legacyKey);
      need(!own.storeCapture(snapshot(B, true), paired).committed() && nvs() == original);
      nvsFaults().failReads.clear();
      nvsFaults().failWrites.insert(legacyKey);
    }
    need(own.storeCapture(snapshot(B, true), paired).committed());
    need(!nvs().count("party") && !nvs().count("pmeta"));
  }
  {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    afterPersistentOperation = [](const char *op, const char *key) {
      if (!strcmp(op, "commit") && !strcmp(key, OWNERSHIP_ROSTER_KEY))
        nvsFaults().failWrites.insert(OWNERSHIP_JOURNAL_KEY);
    };
    need(!OwnershipTransactions(authority).storeCapture(snapshot(B, true), paired).committed());
    need(nvs().count(OWNERSHIP_JOURNAL_KEY));
    reboot();
    need(SaveAuthority{}.replay(paired).authority.status == Status::Committed);
    partyIs(0, snapshot(B, true));
  }
  puts("PASS 20 journal, roster and checkpoint NVS failures, separate TPI1 and cleanup failure");
}

static Bytes backup() {
  Bytes bytes(saveExportSize());
  need(!bytes.empty() && saveExport(bytes.data(), bytes.size()) == bytes.size());
  return bytes;
}

static void bindingAndBackups() {
  Fixture card;
  SaveAuthority authority;
  initial(authority);
  card.directory();
  const auto b = snapshot(B, true), c = snapshot(C, true);
  putFile(B, wire(b)); putFile(C, wire(c));
  OwnershipTransactions own(authority);
  need(own.withdraw(B, 0, paired).committed());
  interrupt(2, [&] { own.activate(B, 0, paired); });
  need(nvs().at(OWNERSHIP_JOURNAL_KEY).size() == OWNERSHIP_JOURNAL_BYTES &&
       nvs().at(OWNERSHIP_ROSTER_KEY).size() == OWNERSHIP_ROSTER_BYTES);
  const auto pending = nvs();
  const auto pendingBackup = backup();
  nvs().clear();
  reboot();
  need(saveImport(pendingBackup.data(), pendingBackup.size()) && nvs() == pending &&
       backup() == pendingBackup);

  const auto otherCard = card.root + "/wrong-card";
  need(fs::create_directories(otherCard + "/collection"));
  SimSd::root = otherCard;
  putFile(B, wire(b));
  reboot();
  const auto blocked = SaveAuthority{}.replay(paired);
  need(blocked.authority.status == Status::OwnershipConflict && !blocked.state && nvs() == pending &&
       !SimSd::writeAttempts && !nvsFaults().writeOpens);
  SimSd::root = card.root;
  reboot();
  auto different = b;
  different.care->joy++;
  putFile(B, wire(different));
  const auto conflict = SaveAuthority{}.replay(paired);
  need(conflict.authority.status == Status::OwnershipConflict && nvs() == pending &&
       getFile(B) == wire(different) && !SimSd::writeAttempts);
  putFile(B, wire(b));

  for (unsigned fault = 0; fault < 4; ++fault) {
    reboot();
    nvs() = pending;
    auto &journal = nvs().at(OWNERSHIP_JOURNAL_KEY);
    if (fault == 0) journal[245] ^= 1;
    if (fault == 1) journal.resize(80);
    if (fault == 2) {
      put16(journal.data() + 4, 2);
      put32(journal.data() + 12, recordCrc(journal.data(), journal.size()));
    }
    if (fault == 3) {
      put32(journal.data() + 16, 127); // checksum-valid but wrong transaction generation
      put32(journal.data() + 12, recordCrc(journal.data(), journal.size()));
    }
    const auto savedBad = nvs();
    need(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipJournalInvalid);
    need(nvs() == savedBad && !nvsFaults().writeOpens && !SimSd::writeAttempts);
  }
  nvs() = pending;
  Bytes future = wire(snapshot(A));
  put16(future.data() + 4, 3);
  putFile(A, future, ".new");
  reboot();
  auto newer = SaveAuthority{}.replay(paired);
  need(newer.sd == COLLECTION_UNSUPPORTED_VERSION && nvs() == pending && getFile(A, ".new") == future);
  need(fs::remove(card.root + path(A, ".new")));
  reboot();
  SaveAuthority recovered;
  need(recovered.replay(paired).authority.status == Status::Committed);
  activeIs(recovered, b);
  partyIs(0, snapshot(A));
  const auto durable = nvs();
  const auto durableBackup = backup();
  nvs().clear();
  reboot();
  need(saveImport(durableBackup.data(), durableBackup.size()) && nvs() == durable);
  SimSd::root = otherCard;
  need(!OwnershipTransactions(recovered).deposit(0, paired).committed());
  need(!SimSd::writeAttempts && nvs() == durable);
  SimSd::root = card.root;
  reboot();
  need(SaveAuthority{}.replay(paired).authority.status == Status::Committed);
  puts("PASS TKPS pending/committed round trips, mixed SD, record conflict and invalid/newer journal");
}

static void lostCrossReferences() {
  Fixture card;
  SaveAuthority authority;
  initial(authority);
  OwnershipTransactions own(authority);
  unsigned writes = 0;
  const RecoveryOptions unknown{};
  need(own.bankActive(0, egg(), unknown).status == Status::ProvenanceUnknown);
  afterPersistentOperation = [](const char *op, const char *key) {
    if (!strcmp(op, "commit") && !strcmp(key, SAVE_AUTHORITY_KEY_B)) throw Cut{};
  };
  try {
    (void)own.bankActive(0, egg(), paired);
  } catch (const Cut &) { ++writes; }
  afterPersistentOperation = nullptr;
  need(writes == 1 && nvs().count(OWNERSHIP_JOURNAL_KEY) && !nvs().count(OWNERSHIP_ROSTER_KEY));
  const auto saved = nvs();
  nvs().erase(OWNERSHIP_JOURNAL_KEY);
  reboot();
  need(SaveAuthority{}.replay(paired).authority.status == Status::OwnershipPending);
  need(!SimSd::writeAttempts && !nvsFaults().writeOpens);
  nvs() = saved;
  need(fs::remove(card.root + path(A)));
  reboot();
  need(!SaveAuthority{}.replay(paired).state && nvs() == saved &&
       !SimSd::writeAttempts && !nvsFaults().writeOpens);
  putFile(A, wire(snapshot(A)));
  reboot();
  need(SaveAuthority{}.replay(paired).authority.status == Status::Committed);
  partyIs(0, snapshot(A));
  puts("PASS committed TPSA requires its roster/journal and exact staged SD destination");
}

static void legacyJournals() {
  Bytes oldTransfer;
  {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    const auto mon = checkpointBankedProfile(snapshot(93)).mon;
    Party legacy;
    legacy.begin();
    need(legacy.commitTransferSlot(1, mon, {93, partyMonFingerprint(mon), COLLECTION_RAISED}));
    party.begin();
    need(collection.begin() == COLLECTION_OK && transfers.begin() == TRANSFER_NO_PENDING);
    interrupt(1, [&] { transfers.deposit(1); });
    oldTransfer = nvs().at("xfer");
    const auto before = nvs();
    need(OwnershipTransactions(authority).storeCapture(snapshot(B, true), paired).status == Status::TransferPending);
    need(nvs() == before);
    reboot();
    SaveAuthority recovered;
    need(recovered.replay(paired).authority.status == Status::Committed && !nvs().count("xfer"));
    need(getFile(93).size() == COLLECTION_RECORD_BYTES);
    need(OwnershipTransactions(recovered).storeCapture(snapshot(B, true), paired).committed());
    need(getFile(93).size() == COLLECTION_RECORD_BYTES);
  }
  {
    Fixture card;
    SaveAuthority authority;
    initial(authority);
    interrupt(2, [&] { OwnershipTransactions(authority).storeCapture(snapshot(B, true), paired); });
    nvs()["xfer"] = oldTransfer;
    const auto before = nvs();
    reboot();
    need(SaveAuthority{}.replay(paired).authority.status == Status::TransferPending);
    need(nvs() == before && !SimSd::writeAttempts && !nvsFaults().writeOpens);
    nvs().erase("xfer");
    Bytes fare(COLLECTION_RECORD_BYTES);
    need(collectionEncode(checkpointBankedProfile(snapshot(A)), fare.data()) == COLLECTION_OK);
    nvs()["fare"] = fare;
    need(SaveAuthority{}.replay(paired).authority.status == Status::FarewellPending && nvs().at("fare") == fare);
    need(!SimSd::writeAttempts && !nvsFaults().writeOpens);
  }
  puts("PASS legacy TPT1 replay before v2 and simultaneous legacy journal barriers");
}

int main() {
  roundTrip();
  captureAndEnding();
  powerCuts();
  negativeSd();
  negativeNvs();
  bindingAndBackups();
  lostCrossReferences();
  legacyJournals();
  printf("%u ownership assertions\n", checks);
}
