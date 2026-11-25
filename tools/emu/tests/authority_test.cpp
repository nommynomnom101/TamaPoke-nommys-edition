#include "save_authority.h"
#include "pokemon_record_wire.h"
#include "save.h"
#include <Preferences.h>
#include <array>

using Status = SaveAuthorityStatus;
using Check = CheckpointStatus;
using namespace PokemonRecordWire;

uint32_t g_seed = 219;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}

static int failures = 0;
static void check(bool ok, const char *description) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", description);
  if (!ok) ++failures;
}

static void need(bool ok) {
  if (!ok) {
    puts("Fixture setup failed");
    exit(1);
  }
}

static void reset() { nvs().clear(); nvsFaults().reset(); }
static void reseal(std::vector<uint8_t> &bytes) {
  put32(bytes.data() + 12, recordCrc(bytes.data(), bytes.size()));
}

struct Owners {
  std::map<uint64_t, OwnerEvidence> banked;
  bool unavailable = false;
  OwnershipProbe probe() {
    return {[](void *ctx, uint64_t id) -> OwnerEvidence {
      const auto &o = *static_cast<Owners *>(ctx);
      if (o.unavailable) return {};
      if (!id && !o.banked.empty()) return {OwnerLocation::Collection};
      auto it = o.banked.find(id);
      return it == o.banked.end() ? OwnerEvidence{OwnerLocation::Absent} : it->second;
    }, this};
  }
};

static SaveState egg() {
  SaveState state;
  auto &life = state.lifecycle;
  life.eggTarget = 133;
  life.eggShiny = true;
  life.starterPick = false;
  life.eggTaps = 2;
  life.eggAge = 1;
  life.eggRegion = 7;
  life.eggByRegion[0] = 133;
  life.eggByRegion[1] = 152;
  life.eggByRegion[7] = 133;
  life.eggTickMs = 31982;
  life.seenEpoch = 1777777777;
  life.inheritedBond = 52;
  life.eggEvoPenalty = 24;
  return state;
}

static void legacy(bool waiting, uint64_t id = 0, uint8_t origin = 1) {
  Preferences p;
  need(p.begin("tamapoke"));
  p.putBool("init", true);
  p.putShort("dexn", waiting ? -1 : 133);
  p.putUInt("age", waiting ? 1 : 615);
  p.putUInt("bexp", 88);
  p.putUInt("seen", 1777777777);
  p.putShort("eggT2", 133);
  p.putBool("eshy", true);
  p.putUChar("crack", 2);
  p.putUChar("reg", 7);
  p.putUChar("evop", 24);
  p.putUChar("bond", 52);
  uint8_t rolls[16] = {};
  put16(rolls + 2, 152);
  put16(rolls + 14, 133);
  p.putBytes("eggR", rolls, sizeof(rolls));
  if (id || origin != 1) {
    uint8_t bytes[8];
    put64(bytes, id);
    p.putBytes("liveid", bytes, sizeof(bytes));
    p.putUChar("liveorg", origin);
  }
  p.putString("tnam", "Trainer");
  p.putString("nick", "Pixel");
  p.putUChar("vol", 8);
  p.putUShort("strk", 10);
  p.putUShort("bstrk", 23);
  p.putUShort("tmedal", 91);
  p.putUShort("qhi", 92);
  const uint8_t masks[] = {0x34, 0x12, 0x67, 0x45};
  p.putBytes("badhX", masks, sizeof(masks));
  uint8_t dex[PLAYER_DEX_BYTES] = {};
  dex[101] = 1;
  p.putBytes("dexreg", dex, sizeof(dex));
  p.putBytes("dexsh", dex, sizeof(dex));
}

struct Candidates {
  std::array<uint64_t, 3> ids{77, 88, 99};
  size_t calls = 0;
  static uint64_t next(void *ctx) {
    auto &c = *static_cast<Candidates *>(ctx);
    return c.calls < c.ids.size() ? c.ids[c.calls++] : 0;
  }
};

static std::vector<uint8_t> exportSave() {
  std::vector<uint8_t> backup(saveExportSize());
  need(!backup.empty() && saveExport(backup.data(), backup.size()) == backup.size());
  return backup;
}

static void playerSlots() {
  reset();
  PlayerState p, out;
  p.badges[6] = 42;
  p.hardBadges[0] = 0x1234;
  p.dex[101] = p.shinyDex[101] = 1;
  strcpy(p.trainerName, "Alex");
  p.region = 4;
  p.wildDueEpoch = 1777778899;
  PlayerCheckpointStore store;
  check(store.load(out).status == Check::Missing, "player slot absence uses its own generation");
  need(store.write(p).generation == 1);
  const auto first = nvs().at(PLAYER_CHECKPOINT_KEY_A);
  p.totalMedals = 47;
  need(store.write(p).generation == 2);
  auto &second = nvs().at(PLAYER_CHECKPOINT_KEY_B);
  check(second.size() == PLAYER_CHECKPOINT_BYTES && !memcmp(second.data(), "TPPL", 4) &&
    get16(second.data() + 4) == 1 && get16(second.data() + 6) == 20 &&
    store.load(out).generation == 2 && out.totalMedals == 47 && out.badges[6] == 42 &&
    out.hardBadges[0] == 0x1234 && out.shinyDex[101] == 1 && out.region == 4 &&
    out.wildDueEpoch == p.wildDueEpoch && !strcmp(out.trainerName, "Alex"),
    "TPPL v1 round trip preserves expanded player state");
  second[50] ^= 1;
  check(store.load(out).generation == 1 && out.totalMedals == 0,
    "standalone player pair recovers the intact peer on corruption");
  auto &a = nvs().at(PLAYER_CHECKPOINT_KEY_A);
  a[50] ^= 1;
  const auto broken = nvs();
  check(store.write(p).status == Check::Corrupt && nvs() == broken,
    "existing corrupt player slots cannot seed a replacement");
  a = first;
  second = first;
  check(store.load(out).status == Check::AmbiguousGeneration, "equal player generations block");
  put32(second.data() + 16, 0x80000001u);
  reseal(second);
  check(store.load(out).status == Check::AmbiguousGeneration, "half-range player generations block");
  put16(second.data() + 4, 3);
  reseal(second);
  check(store.write(p).status == Check::UnsupportedVersion, "future player format blocks overwrite");
  nvs().erase(PLAYER_CHECKPOINT_KEY_B);
  nvsFaults().loseReadback.insert(PLAYER_CHECKPOINT_KEY_B);
  check(store.write(p).status == Check::VerifyFailed &&
    store.write(p).status == Check::WriteSuspended &&
    store.load(out).generation == 1, "player write failure is quarantined for the session");
  nvsFaults().reset();
  PlayerCheckpointStore reboot;
  check(reboot.load(out).generation == 2 && out.totalMedals == 47,
    "player restart revalidates bytes emitted before a readback failure");
}

static void absenceAndLegacy() {
  reset();
  Owners owners;
  SaveState out;
  SaveAuthority authority;
  nvsFaults().missingNamespace = true;
  check(authority.inspect(owners.probe(), out).status == Status::NewDevice && nvs().empty(),
    "new device requires confirmed empty NVS and banked storage");
  owners.unavailable = true;
  check(authority.inspect(owners.probe(), out).status == Status::OwnershipUnknown,
    "unknown inventory cannot prove fresh initialization");
  owners.unavailable = false;
  nvsFaults().reset();
  nvs()["age"] = {0, 0, 0, 0};
  check(authority.inspect(owners.probe(), out).status == Status::LegacyInvalid,
    "legacy data without a complete init marker cannot initialize");
  reset();
  legacy(true);
  const auto oldOnly = exportSave();
  nvs().clear();
  need(saveImport(oldOnly.data(), oldOnly.size()));
  check(authority.inspect(owners.probe(), out).status == Status::Legacy &&
    !out.pokemon && out.lifecycle.eggTarget == 133, "legacy-only TKPS still imports and classifies");
  nvs()[PLAYER_CHECKPOINT_KEY_A] = {1};
  auto result = authority.stageMigration(owners.probe(), nullptr);
  check(result.status == Status::OrphanCheckpoints && result.player.status == Check::InvalidSize &&
    nvs().at(PLAYER_CHECKPOINT_KEY_A) == std::vector<uint8_t>{1},
    "present checkpoint damage blocks migration without rewriting keys");
  nvs().erase(PLAYER_CHECKPOINT_KEY_A);
  // Old Kanto layout used indexed species and indexed egg targets.
  nvs().erase("dexn");
  nvs().erase("eggT2");
  nvs()["spec"] = {0xff};
  nvs()["eggT"] = {6};
  check(authority.inspect(owners.probe(), out).status == Status::Legacy && out.lifecycle.eggTarget == 7,
    "historical indexed egg migrates using the saved roll");
  nvs().erase("eggT");
  result = authority.stageMigration(owners.probe(), nullptr);
  check(result.status == Status::LegacyInvalid && !strcmp(result.key, "eggT"),
    "missing egg target is an uncertain save, with no synthesized egg");

  reset();
  legacy(true);
  need(authority.stageMigration(owners.probe(), nullptr).status == Status::Prepared);
  need(authority.resume(owners.probe()).status == Status::Committed);
  need(authority.inspect(owners.probe(), out).status == Status::Committed);
  check(!out.pokemon && out.lifecycle.eggTarget == 133 && out.lifecycle.eggShiny &&
    out.lifecycle.eggAge == 1 && out.lifecycle.eggTaps == 2 && out.lifecycle.eggByRegion[1] == 152 &&
    out.lifecycle.inheritedBond == 52 && out.lifecycle.eggEvoPenalty == 24 &&
    out.player.totalMedals == 91 && out.player.volume == 8 && out.player.hardBadges[2] == 0x4567 &&
    out.player.dex[101] == 1 && !nvs().count(POKEMON_CHECKPOINT_KEY_A),
    "migrated egg retains its hatch roll, progress, parent bond and player progress");
}

static void migrationFailures() {
  Owners owners;
  owners.banked[77] = {OwnerLocation::Party};
  owners.banked[88] = {OwnerLocation::Collection};
  const char *boundaries[] = {SAVE_AUTHORITY_KEY_A, PLAYER_CHECKPOINT_KEY_A,
                             POKEMON_CHECKPOINT_KEY_A, SAVE_AUTHORITY_KEY_B};
  bool all = true;
  for (const char *key : boundaries) {
    for (int fault = 0; fault < 4; ++fault) {
      reset();
      legacy(false);
      const NvsStore old = nvs();
      Candidates ids;
      if (fault == 0) nvsFaults().failWrites.insert(key);
      if (fault == 1) nvsFaults().shortBlobWrites[key] = 11;
      if (fault == 2) nvsFaults().loseReadback.insert(key);
      if (fault == 3) nvsFaults().failBlobCommits.insert(key);
      SaveAuthority attempt;
      auto result = attempt.stageMigration(owners.probe(), Candidates::next, &ids);
      if (result.status == Status::Prepared) result = attempt.resume(owners.probe());
      all &= result.status == Status::PersistenceFailed && result.key && !strcmp(result.key, key);
      const auto writes = nvsFaults().blobWriteAttempts;
      all &= attempt.resume(owners.probe()).status == Status::WriteSuspended &&
             nvsFaults().blobWriteAttempts == writes;
      for (const auto &field : old) all &= nvs().at(field.first) == field.second;
      nvsFaults().reset();

      SaveAuthority restarted;
      SaveState out;
      result = restarted.inspect(owners.probe(), out);
      if (key == boundaries[0] && fault == 0) {
        all &= result.status == Status::Legacy && !out.pokemon->id;
        continue;
      }
      if (key == boundaries[0] && fault == 1) {
        all &= result.status == Status::CheckpointError && !out.pokemon;
        continue;
      }
      all &= result.status == Status::Prepared || result.status == Status::Committed;
      const size_t attempts = ids.calls;
      result = restarted.stageMigration(owners.probe(), Candidates::next, &ids);
      all &= ids.calls == attempts;
      all &= restarted.resume(owners.probe()).status == Status::Committed;
      all &= restarted.inspect(owners.probe(), out).status == Status::Committed &&
             out.pokemon && out.pokemon->id == 99 && out.pokemon->origin == SnapshotOrigin::Raised;
      const auto recovered = nvsFaults().blobWriteAttempts;
      SaveAuthority again;
      all &= again.resume(owners.probe()).status == Status::Committed &&
             nvsFaults().blobWriteAttempts == recovered;
    }
  }
  check(all, "all four migration boundaries handle refusal, tear, uncertain commit and lost readback");

  reset();
  legacy(false, 42, 2);
  SaveAuthority store;
  SaveState out;
  Candidates unused;
  need(store.stageMigration(owners.probe(), Candidates::next, &unused).status == Status::Prepared);
  const auto before = nvs().at("tmedal");
  nvs()["tmedal"] = {93, 0};
  check(store.resume(owners.probe()).status == Status::LegacyChanged && unused.calls == 0,
    "migration refuses a changed legacy projection and never reallocates an existing ID");
  nvs()["tmedal"] = before;
  need(store.resume(owners.probe()).status == Status::Committed);
  need(store.inspect(owners.probe(), out).status == Status::Committed);
  check(out.pokemon->id == 42 && out.pokemon->origin == SnapshotOrigin::Caught &&
    out.pokemon->care->battleExp == 88 && out.pokemon->care->ageMinutes == 615 &&
    out.pokemon->care->activeTickMs == 0, "legacy Caught identity and independent time/EXP survive");
}

static void stageFare(const CollectionRecord &record) {
  std::vector<uint8_t> bytes(COLLECTION_RECORD_BYTES);
  need(collectionEncode(record, bytes.data()) == COLLECTION_OK);
  nvs()["fare"] = bytes;
}

static void stageTpt(const CollectionRecord &record) {
  std::vector<uint8_t> bytes(16 + 2 * COLLECTION_RECORD_BYTES);
  memcpy(bytes.data(), "TPT1", 4);
  put16(bytes.data() + 4, 1);
  put16(bytes.data() + 6, bytes.size());
  bytes[12] = 1;
  bytes[13] = 1;
  need(collectionEncode(record, bytes.data() + 16) == COLLECTION_OK);
  uint32_t crc = 0xffffffffu;
  for (uint8_t byte : bytes) {
    crc ^= byte;
    for (int i = 0; i < 8; ++i)
      crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  put32(bytes.data() + 8, ~crc);
  nvs()["xfer"] = bytes;
}

static void ownershipAndHatch() {
  reset();
  legacy(false, 42, 2);
  Owners owners;
  SaveAuthority store;
  SaveState active, out;
  need(store.stageMigration(owners.probe(), nullptr).status == Status::Prepared);
  need(store.resume(owners.probe()).status == Status::Committed);
  need(store.inspect(owners.probe(), active).status == Status::Committed);
  const auto profile = checkpointBankedProfile(*active.pokemon);
  check(profile.mon.level == 12, "banked profile uses real age plus individual battle EXP");

  owners.banked[42] = {OwnerLocation::Party, profile};
  check(store.inspect(owners.probe(), out).status == Status::OwnershipConflict && !out.pokemon,
    "a CRC-valid active checkpoint cannot duplicate a party owner");
  owners.banked.clear();
  stageTpt(profile);
  check(store.inspect(owners.probe(), out).status == Status::TransferPending,
    "pending TPT1 takes precedence over checkpoint generation");
  nvs()["xfer"][47] ^= 1;
  check(store.resume(owners.probe()).status == Status::TransferInvalid,
    "damaged TPT1 blocks lifecycle resume");
  nvs().erase("xfer");
  stageFare(profile);
  auto result = store.inspect(owners.probe(), out);
  check(result.status == Status::FarewellPending && result.identity == 42 &&
    result.owner == OwnerLocation::Absent && !out.pokemon,
    "legacy farewell marker blocks an active checkpoint even before its destination exists");
  nvs()["fare"][22] ^= 1;
  check(store.inspect(owners.probe(), out).status == Status::FarewellInvalid,
    "damaged farewell marker is not absence");
  nvs().erase("fare");

  SaveState next = egg();
  next.player = active.player;
  next.lifecycle.lastEnd = next.lifecycle.ending = Ending::Release;
  next.lifecycle.handover = true;
  next.pokemon = active.pokemon;
  need(store.stageChange(owners.probe(), next).status == Status::Prepared);
  SaveAuthority reboot;
  check(reboot.inspect(owners.probe(), out).status == Status::Prepared && !out.pokemon,
    "a prepared release blocks active use while preserving the next egg and outgoing snapshot");
  need(reboot.resume(owners.probe()).status == Status::HandoverPending);
  need(reboot.inspect(owners.probe(), out).status == Status::HandoverPending);
  check(out.lifecycle.kind == ActiveKind::Egg && out.lifecycle.handover &&
    out.pokemon->id == 42 && out.lifecycle.eggTickMs == 31982,
    "handed-over Pokémon belongs to the journal while the exact egg awaits storage");
  owners.banked[42] = {OwnerLocation::Duplicate, profile};
  check(reboot.inspect(owners.probe(), out).status == Status::OwnershipConflict,
    "two banked locations block a pending handover");
  owners.banked[42] = {OwnerLocation::Collection, profile};
  owners.banked[42].record.origin = COLLECTION_RAISED;
  check(reboot.inspect(owners.probe(), out).status == Status::OwnershipConflict,
    "same banked ID with a conflicting origin cannot acknowledge the handover");
  owners.banked[42] = {OwnerLocation::Collection, profile};
  stageFare(profile);
  need(reboot.inspect(owners.probe(), out).status == Status::HandoverStored);
  next.pokemon.reset();
  next.lifecycle.handover = false;
  next.lifecycle.ending = Ending::None;
  next.lifecycle.seenEpoch += 240;
  check(reboot.stageChange(owners.probe(), next).status == Status::FarewellPending,
    "matching legacy farewell must be reconciled and cleared before acknowledgement");
  nvs().erase("fare");
  // Tear the newer commit while the outgoing Pokémon is already stored.
  nvs().at(SAVE_AUTHORITY_KEY_B)[24] ^= 1;
  check(reboot.resume(owners.probe()).status == Status::HandoverStored,
    "replaying a handover accepts its verified destination and never revives the outgoing ID");
  need(reboot.stageChange(owners.probe(), next).status == Status::Prepared);
  owners.banked.erase(42);
  check(reboot.resume(owners.probe()).status == Status::OwnershipConflict,
    "acknowledgement rechecks durable storage after reboot");
  owners.banked[42] = {OwnerLocation::Collection, profile};
  need(reboot.resume(owners.probe()).status == Status::Committed);
  need(reboot.inspect(owners.probe(), out).status == Status::Committed && !out.pokemon);

  SaveState hatch;
  hatch.player = out.player;
  hatch.player.dex[(133 - 1) / 8] |= (1 << ((133 - 1) % 8));
  hatch.player.shinyDex[(133 - 1) / 8] |= (1 << ((133 - 1) % 8));
  hatch.lifecycle.kind = ActiveKind::Pokemon;
  hatch.lifecycle.lastEnd = out.lifecycle.lastEnd;
  hatch.lifecycle.seenEpoch = out.lifecycle.seenEpoch;
  hatch.pokemon = PokemonSnapshot{};
  hatch.pokemon->id = 51;
  hatch.pokemon->dex = 133;
  hatch.pokemon->shiny = true;
  hatch.pokemon->care.emplace().evoPenalty = 24;
  nvsFaults().failWrites.insert(POKEMON_CHECKPOINT_KEY_B);
  need(reboot.stageChange(owners.probe(), hatch).status == Status::Prepared);
  need(reboot.resume(owners.probe()).status == Status::PersistenceFailed);
  nvsFaults().reset();
  SaveAuthority afterHatch;
  need(afterHatch.resume(owners.probe()).status == Status::Committed);
  need(afterHatch.inspect(owners.probe(), out).status == Status::Committed);
  check(out.pokemon->id == 51 && out.pokemon->shiny && out.pokemon->care->evoPenalty == 24 &&
    out.player.shinyDex[16] & 16, "interrupted hatch commits the same individual, roll and Dex registration");
}

static void backupAndConflicts() {
  reset();
  legacy(false, 21, 2);
  Owners owners;
  SaveAuthority authority;
  SaveState state, out;
  need(authority.stageMigration(owners.probe(), nullptr).status == Status::Prepared);
  need(authority.resume(owners.probe()).status == Status::Committed);
  need(authority.inspect(owners.probe(), state).status == Status::Committed);
  const auto oldCommit = nvs().at(SAVE_AUTHORITY_KEY_B);
  state.player.totalMedals = 300;
  state.pokemon->care->ageMinutes = 700;
  ++state.lifecycle.seenEpoch;
  need(authority.stageChange(owners.probe(), state).status == Status::Prepared);
  auto differentCommit = oldCommit;
  ++differentCommit[56];  // Same generation and members, different clock anchor.
  reseal(differentCommit);
  nvs()[SAVE_AUTHORITY_KEY_B] = differentCommit;
  check(authority.resume(owners.probe()).status == Status::ReferenceMismatch,
    "a prepared intent does not adopt a different valid predecessor from a restored backup");
  nvs()[SAVE_AUTHORITY_KEY_B] = oldCommit;
  need(authority.resume(owners.probe()).status == Status::Committed);
  need(nvs().count(PLAYER_CHECKPOINT_KEY_A) && nvs().count(PLAYER_CHECKPOINT_KEY_B) &&
    nvs().count(POKEMON_CHECKPOINT_KEY_A) && nvs().count(POKEMON_CHECKPOINT_KEY_B) &&
    nvs().at(SAVE_AUTHORITY_KEY_A).size() == SAVE_AUTHORITY_INTENT_BYTES &&
    nvs().at(SAVE_AUTHORITY_KEY_B).size() == SAVE_AUTHORITY_COMMIT_BYTES);
  const auto saved = nvs();
  const auto backup = exportSave();
  nvs().clear();
  need(saveImport(backup.data(), backup.size()));
  auto result = authority.inspect(owners.probe(), out);
  check(nvs() == saved && exportSave() == backup && result.status == Status::Committed &&
    result.player.generation == 2 && result.pokemon.generation == 2 &&
    result.authority.generation == 4 && out.player.totalMedals == 300 &&
    out.pokemon->care->ageMinutes == 700 && out.lifecycle.seenEpoch == state.lifecycle.seenEpoch,
    "TKPS preserves all six slots exactly and the committed tuple wins over divergent legacy values");

  nvs().at(PLAYER_CHECKPOINT_KEY_B)[65] ^= 1;
  check(authority.inspect(owners.probe(), out).status == Status::ReferenceMismatch,
    "authority does not silently lose progress by falling back to older player payload");
  check(authority.resume(owners.probe()).status == Status::Committed && nvs() == saved,
    "immediate intent reconstructs one damaged player slot byte-for-byte");
  nvs().at(POKEMON_CHECKPOINT_KEY_B) = nvs().at(POKEMON_CHECKPOINT_KEY_A);
  const auto mixed = exportSave();
  nvs().clear();
  need(saveImport(mixed.data(), mixed.size()));
  const auto writes = nvsFaults().blobWriteAttempts;
  check(authority.inspect(owners.probe(), out).status == Status::ReferenceMismatch &&
    authority.resume(owners.probe()).status == Status::ReferenceMismatch &&
    nvsFaults().blobWriteAttempts == writes,
    "valid TKPS CRC cannot bless a different valid Pokémon generation at a referenced key");
  nvs() = saved;
  state.player.gameHi++;
  need(authority.stageChange(owners.probe(), state).status == Status::Prepared);
  need(authority.resume(owners.probe()).status == Status::Committed);
  result = authority.inspect(owners.probe(), out);
  check(result.player.generation == 3 && result.pokemon.generation == 2,
    "player-only changes advance the independent player generation");
  const auto unchanged = nvsFaults().blobWriteAttempts;
  check(authority.stageChange(owners.probe(), state).status == Status::Committed &&
    nvsFaults().blobWriteAttempts == unchanged, "identical state stages zero writes");

  // A newer unreferenced Pokemon snapshot is not the active authority.
  auto foreign = nvs().at(POKEMON_CHECKPOINT_KEY_B);
  put32(foreign.data() + 16, 8);
  reseal(foreign);
  nvs()[POKEMON_CHECKPOINT_KEY_A] = foreign;
  result = authority.inspect(owners.probe(), out);
  check(result.status == Status::Committed && result.pokemon.generation == 2,
    "a higher independent Pokémon generation cannot override a committed reference");
}

static void clockAndScheduling() {
  reset();
  Owners owners;
  SaveAuthority store;
  SaveState initial = egg(), out;
  initial.lifecycle.starterPick = true;
  need(store.stageInitial(owners.probe(), initial).status == Status::Prepared);
  need(store.resume(owners.probe()).status == Status::Committed);
  need(store.inspect(owners.probe(), out).status == Status::Committed);
  const uint32_t anchor = out.lifecycle.seenEpoch;
  auto plan = planOffline(out, anchor + 240);
  check(!plan.minutes && plan.nextEpoch == anchor + 240 && plan.activeTickMs == 31982 &&
    plan.lastTickMs(3) == 3u - 31982u && out.lifecycle.starterPick,
    "starter selection pauses offline catch-up and preserves the active-tick phase");
  out.lifecycle.starterPick = false;
  check(!planOffline(out, 0).minutes && planOffline(out, 0).nextEpoch == anchor &&
    planOffline(out, anchor - 3600).nextEpoch == anchor &&
    planOffline(out, anchor - 3600, true).nextEpoch == anchor - 3600,
    "missing or backward RTC keeps its anchor until an explicit clock set");
  check(!planOffline(out, anchor + 119).minutes && planOffline(out, anchor + 120).minutes == 2 &&
    planOffline(out, anchor + 30UL * 86400).minutes == 14 * 1440,
    "offline planning applies the legacy floor and two-week cap");
  out.lifecycle.anchorUncertain = true;
  plan = planOffline(out, anchor + 3600);
  check(!plan.minutes && !plan.anchorUncertain && plan.nextEpoch == anchor + 3600 &&
    planOffline(out, 0).anchorUncertain,
    "progress saved during an RTC gap rebases once without charging overlapping time");
  out.lifecycle.anchorUncertain = false;

  out.lifecycle.seenEpoch = anchor + 240;
  need(store.stageChange(owners.probe(), out).status == Status::Prepared);
  need(store.resume(owners.probe()).status == Status::Committed);
  SaveAuthority restarted;
  need(restarted.inspect(owners.probe(), out).status == Status::Committed);
  plan = planOffline(out, anchor + 240);
  check(!plan.minutes && plan.activeTickMs == 31982, "a committed RTC rebase prevents duplicate catch-up");
  out.lifecycle.kind = ActiveKind::Pokemon;
  out.pokemon.emplace().care.emplace().activeTickMs = 39651;
  out.lifecycle.frozen = true;
  plan = planOffline(out, anchor + 600);
  check(!plan.minutes && plan.activeTickMs == 39651 && plan.nextEpoch == anchor + 600,
    "frozen companion and off-focus time do not accrue active aging");
  out.lifecycle.frozen = false;
  check(!planOffline(out, anchor + 3600, true).minutes,
    "activation can explicitly rebase without charging storage time");

  CheckpointSchedule schedule;
  uint32_t start = 0xfffffff0u;
  schedule.markDirty(start);
  schedule.markDirty(start + 250000);
  check(!schedule.due(start + 299999, true) && !schedule.due(start + 300000, false) &&
    schedule.due(start + 300000, true), "dirty saves coalesce for five minutes and wait for idle");
  schedule.finished(false);
  schedule.markDirty(start + 600000);
  check(!schedule.due(start + 900000, true), "failure suspends automatic retries for the session");
}

int main() {
  playerSlots();
  absenceAndLegacy();
  migrationFailures();
  ownershipAndHatch();
  backupAndConflicts();
  clockAndScheduling();
  return failures != 0;
}
