#include "pet.h"
#include "pokemon_checkpoint.h"
#include "pokemon_record_wire.h"
#include "save.h"
#include <nvs.h>
#include <vector>

using namespace PokemonRecordWire;
using Status = CheckpointStatus;
using Bytes = std::vector<uint8_t>;
static constexpr const char *A = POKEMON_CHECKPOINT_KEY_A;
static constexpr const char *B = POKEMON_CHECKPOINT_KEY_B;
static constexpr size_t HEADER = 20;

uint32_t g_seed = 107;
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

static void check(bool ok, const char *message) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", message);
  if (!ok) ++failures;
}

static void freshNvs() {
  nvs().clear();
  nvsFaults().reset();
}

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
  s.moves[0] = 1; s.moves[1] = 8; s.moves[2] = 6; s.moves[3] = 68;
  auto &c = s.care.emplace();
  c.ageMinutes = 0x12345678; c.battleExp = 4321; c.farewellDeclinedAge = 5700;
  c.activeTickMs = 59374;
  c.fullness = 63; c.joy = 41; c.energy = 97; c.hygiene = 25; c.weight = 37;
  c.poops = 2; c.bond = 84; c.berryKnown = true; c.sleeping = true;
  c.careMistakes = 17; c.mistakeCooldown = 59; c.neglectTicks = 6; c.goodTicks = 58;
  c.bondToday = 24; c.bondAccountingDay = 20874;
  c.sleepMode = 2; c.evoPenalty = 24; c.evoDeclinedLv = 19; c.lastLearnLevel = 22;
  c.learnQCount = 3; c.learnQueue[0] = 5; c.learnQueue[1] = 7; c.learnQueue[2] = 9;
  return s;
}

static Bytes encoded(const PokemonSnapshot &snapshot) {
  Bytes bytes(POKEMON_SNAPSHOT_BYTES);
  if (snapshotEncode(snapshot, bytes.data(), bytes.size()) != SnapshotStatus::Ok) std::abort();
  return bytes;
}

static bool sameSnapshot(const PokemonSnapshot &a, const PokemonSnapshot &b) {
  return snapshotValidate(a) == SnapshotStatus::Ok && encoded(a) == encoded(b);
}

static Bytes writeFirst(PokemonCheckpointStore &store, const PokemonSnapshot &snapshot) {
  auto result = store.write(snapshot);
  if (result.status != Status::Ok || !nvs().count(A)) std::abort();
  return nvs().at(A);
}

static void seal(Bytes &bytes) {
  put32(bytes.data() + 12, recordCrc(bytes.data(), bytes.size()));
}

static void setGeneration(Bytes &bytes, uint32_t generation) {
  put32(bytes.data() + 16, generation);
  seal(bytes);
}

static void creationAndRecovery() {
  freshNvs();
  nvsFaults().missingNamespace = true;
  PokemonCheckpointStore store;
  PokemonSnapshot s = sample(), out;
  out.id = 72;
  auto result = store.load(out);
  check(result.status == Status::Missing && result.slots[0].status == Status::Missing &&
        result.slots[1].status == Status::Missing && nvs().empty() && out.id == 72,
        "a missing namespace is read-only and leaves output untouched");
  PokemonSnapshot invalid = s;
  invalid.id = 0;
  check(store.write(invalid).status == Status::InvalidSnapshot && nvs().empty(),
        "a complete snapshot requires an existing stable identity");
  invalid = s;
  invalid.care.reset();
  invalid.legacyLevel = 75;
  check(store.write(invalid).status == Status::InvalidSnapshot && nvs().empty(),
        "a v1 banked profile cannot be checkpointed as v2");

  result = store.write(s);
  check(result.status == Status::Ok && result.slot == 0 && result.generation == 1 &&
        result.slots[0].generation == 1 && nvs().size() == 1 && nvs().count(A),
        "first verified write creates only A at generation 1");
  const auto first = nvs().at(A);
  check(first.size() == POKEMON_CHECKPOINT_BYTES &&
        memcmp(first.data(), "TPNC\x01\x00\x14\x00\x7a\x00\x00\x00", 12) == 0 &&
        get32(first.data() + 12) == 0xae1d8bcfu &&  // Independently calculated with zlib.
        Bytes(first.begin() + HEADER, first.end()) == encoded(s),
        "record uses the portable TPNC envelope and exact TPC1 v2 bytes");
  PokemonCheckpointStore restarted;
  check(restarted.load(out).slot == 0 && sameSnapshot(out, s), "restart can recover from A only");
  auto newer = s;
  newer.care->ageMinutes += 7;
  newer.care->battleExp += 23;
  newer.care->careMistakes += 2;
  result = restarted.write(newer);
  check(result.status == Status::Ok && result.slot == 1 && result.generation == 2 &&
        nvs().at(A) == first, "second write targets B and preserves A exactly");
  const auto second = nvs().at(B);
  PokemonCheckpointStore anotherRestart;
  check(anotherRestart.load(out).slot == 1 && sameSnapshot(out, newer), "restart prefers newer B");
  nvs().erase(A);
  check(anotherRestart.load(out).slot == 1 && sameSnapshot(out, newer), "restart can recover from B only");
  nvs()[A] = first;
  result = anotherRestart.write(newer);
  check(result.status == Status::Ok && result.slot == 0 && result.generation == 3 &&
        nvs().at(B) == second, "third write targets A and preserves B exactly");

  nvs()[A][16] ^= 0x80;
  const auto damaged = nvs();
  const auto randomSeed = g_seed;
  for (int n = 0; n < 5; ++n) {
    PokemonCheckpointStore recovery;
    result = recovery.load(out);
    check(result.status == Status::Ok && result.slots[0].status == Status::Corrupt &&
          result.slot == 1 && result.generation == 2 && sameSnapshot(out, newer) &&
          nvs() == damaged && g_seed == randomSeed,
          "repeated recovery preserves exact identity, age, EXP, care and pending decisions");
  }
  PokemonCheckpointStore recovery;
  result = recovery.write(s);
  check(result.status == Status::Ok && result.slot == 0 && result.generation == 3 &&
        nvs().at(B) == second, "repair by explicit write targets only the damaged peer");
}

static void invalidAndAmbiguous() {
  freshNvs();
  PokemonCheckpointStore store;
  auto s = sample();
  auto valid = writeFirst(store, s);
  PokemonSnapshot out;
  out.id = 77;
  auto blocked = [&](Status status, const char *message) {
    auto before = nvs();
    auto loaded = store.load(out);
    auto written = store.write(s);
    check(loaded.status == status && written.status == status && out.id == 77 &&
          nvs() == before && nvsFaults().blobWriteAttempts == 1, message);
  };

  nvs()[B] = valid;
  blocked(Status::AmbiguousGeneration, "equal generations are ambiguous even for identical bytes");
  setGeneration(nvs()[B], 0x80000001u);
  blocked(Status::AmbiguousGeneration, "exact half-range generations are ambiguous");
  nvs()[B] = valid;
  put16(nvs()[B].data() + 4, 2);
  nvs()[B].push_back(0x55);
  put32(nvs()[B].data() + 8, (uint32_t)nvs()[B].size());
  seal(nvs()[B]);
  blocked(Status::UnsupportedVersion, "CRC-valid future envelope blocks selection and mutation");
  nvs()[B] = valid;
  put16(nvs()[B].data() + HEADER + 4, 3);
  seal(nvs()[B]);
  blocked(Status::UnsupportedVersion, "future TPC1 payload is distinct from corruption");
  nvs()[B].resize(POKEMON_CHECKPOINT_READ_LIMIT + 1);
  blocked(Status::Oversize, "oversized peer is preserved without an unbounded read");
  nvs()[B] = valid;
  nvsFaults().failReads.insert(B);
  blocked(Status::NvsReadError, "unreadable peer cannot masquerade as missing or be overwritten");
  nvsFaults().failReads.clear();
  nvsFaults().failBegin = true;
  blocked(Status::NvsReadError, "namespace open error is distinct from missing");
  nvsFaults().failBegin = false;

  nvs()[A].resize(19);
  nvs()[B].pop_back();
  blocked(Status::InvalidSize, "short records and inconsistent declared lengths cannot be used");
  nvs()[A] = valid;
  nvs()[A][0] = 'X';
  nvs()[B] = valid;
  nvs()[B][HEADER + 58] ^= 0x80;
  seal(nvs()[B]);  // Only the inner CRC is now wrong.
  blocked(Status::Corrupt, "two corrupt slots block writes and leave the output untouched");

  nvs().erase(A);
  nvs()[B] = valid;
  nvsFaults().wrongBlobType.insert(B);
  blocked(Status::Corrupt, "a key hidden by a typed blob lookup is present and corrupt");
  nvsFaults().wrongBlobType.clear();
  nvs()[B][HEADER + 72] = 101;
  put32(nvs()[B].data() + HEADER + 12, recordCrc(nvs()[B].data() + HEADER, POKEMON_SNAPSHOT_BYTES));
  seal(nvs()[B]);
  blocked(Status::Corrupt, "valid CRCs cannot bypass snapshot field validation");
}

static void rollover() {
  freshNvs();
  PokemonCheckpointStore store;
  const auto s = sample();
  auto first = writeFirst(store, s);
  // Start with MAX in A and MAX-1 in B. The successor belongs in B even
  // when a restored pair uses different key parity from the normal writer.
  setGeneration(first, UINT32_MAX);
  nvs()[A] = first;
  auto previous = first;
  setGeneration(previous, UINT32_MAX - 1);
  nvs()[B] = previous;
  auto result = store.write(s);
  check(result.status == Status::Ok && result.slot == 1 && result.generation == 0 &&
        nvs().at(A) == first, "writing past UINT32_MAX wraps to zero in the alternate slot");
  PokemonSnapshot out;
  PokemonCheckpointStore restarted;
  result = restarted.load(out);
  check(result.status == Status::Ok && result.slot == 1 && result.generation == 0 &&
        sameSnapshot(out, s), "unsigned serial ordering recognizes zero after UINT32_MAX");
  result = restarted.write(s);
  check(result.status == Status::Ok && result.slot == 0 && result.generation == 1,
        "subsequent writes continue alternating after rollover");
}

static void faults() {
  for (int mode = 0; mode < 6; ++mode) {
    freshNvs();
    PokemonCheckpointStore store;
    const auto s = sample();
    auto first = writeFirst(store, s);
    auto changed = s;
    changed.care->ageMinutes++;
    Status expected;
    switch (mode) {
      case 0:
        nvsFaults().failWrites.insert(B);
        expected = Status::NvsWriteError;
        break;
      case 1:
        nvsFaults().shortBlobWrites[B] = 53;
        expected = Status::NvsWriteError;
        break;
      case 2:
        nvsFaults().failCommit = true;
        expected = Status::NvsCommitError;
        break;
      case 3:
        nvsFaults().loseReadback.insert(B);
        expected = Status::VerifyFailed;
        break;
      case 4: {
        auto different = first;
        setGeneration(different, 2);
        nvsFaults().blobWriteReplacements[B] = different;
        expected = Status::VerifyFailed;
        break;
      }
      default:
        nvsFaults().blobWriteReplacements[B] = Bytes(first.begin(), first.begin() + 53);
        expected = Status::VerifyFailed;
        break;
    }
    auto result = store.write(changed);
    check(result.status == expected && result.slot == 1 && nvs().at(A) == first,
          "failed write, commit or readback leaves the previous verified slot intact");
    if (mode == 0) check(result.nvsError == ESP_ERR_NVS_NOT_ENOUGH_SPACE && !nvs().count(B),
                         "capacity rejection is returned without erasing any slot");
    if (mode == 1) check(nvs().at(B).size() == 53, "short write leaves a torn alternate fixture");
    if (mode == 3) check(result.slots[1].status == Status::NvsReadError &&
                         result.nvsError == ESP_ERR_NVS_INVALID_STATE,
                         "readback I/O error identifies the verification stage and NVS error");
    if (mode == 4) check(result.slots[1].status == Status::Unverified,
                         "a different CRC-valid record with the expected generation fails exact verification");
    if (mode == 5) check(result.slots[1].status == Status::InvalidSize,
                         "a reported success with truncated stored bytes fails exact verification");
    size_t attempts = nvsFaults().blobWriteAttempts;
    auto afterFault = nvs();
    bool suspended = true;
    for (int frame = 0; frame < 1000; ++frame)
      suspended &= store.write(changed).status == Status::WriteSuspended;
    check(suspended && nvsFaults().blobWriteAttempts == attempts && nvs() == afterFault,
          "repeated requests after a write fault issue zero additional NVS writes");
    PokemonSnapshot out;
    result = store.load(out);
    check(result.status == Status::Ok && result.slot == 0 && result.generation == 1 &&
          result.slots[1].status == Status::Unverified && sameSnapshot(out, s),
          "failed target never advances the accepted generation in the session");

    nvsFaults().reset();
    if (mode == 2) nvs().erase(B);  // Power cut before the staged value became durable.
    PokemonCheckpointStore restarted;
    result = restarted.load(out);
    const bool validAlternate = mode == 3 || mode == 4;
    check(result.status == Status::Ok && result.slot == (validAlternate ? 1 : 0) &&
          sameSnapshot(out, mode == 3 ? changed : s) && nvs().at(A) == first,
          "restart selects by complete persisted bytes and leaves the fallback intact");
  }

  freshNvs();
  PokemonCheckpointStore full;
  writeFirst(full, sample());
  check(full.write(sample()).status == Status::Ok, "both slots are populated before capacity failure");
  auto twoValid = nvs();
  nvsFaults().failWrites.insert(A);
  check(full.write(sample()).status == Status::NvsWriteError && nvs() == twoValid,
        "capacity failure cannot delete either valid slot to make room");

  freshNvs();
  PokemonCheckpointStore firstAttempt;
  PokemonSnapshot out;
  out.id = 98;
  nvsFaults().shortBlobWrites[A] = 7;
  check(firstAttempt.write(sample()).status == Status::NvsWriteError &&
        firstAttempt.load(out).status == Status::Unverified && out.id == 98,
        "an interrupted first write cannot masquerade as a clean migration");
  PokemonCheckpointStore rebooted;
  check(rebooted.load(out).status == Status::InvalidSize && out.id == 98,
        "a torn first record is still present after restart");
}

static void backup() {
  freshNvs();
  Preferences legacy;
  legacy.begin("tamapoke");
  legacy.putBool("init", true);
  legacy.putUChar("ivat", 17);
  legacy.putUInt("age", 224);
  legacy.putUInt("bexp", 10);
  legacy.putShort("dexn", 25);
  legacy.putString("tnam", "PLAYER");
  legacy.end();
  const auto legacyState = nvs();
  PokemonCheckpointStore store;
  PokemonSnapshot out;
  check(store.load(out).status == Status::Missing && nvs() == legacyState,
        "legacy scalar state survives an absent-checkpoint scan");
  Bytes oldBackup(saveExportSize());
  check(saveExport(oldBackup.data(), oldBackup.size()) == oldBackup.size() && !oldBackup.empty(),
        "TKPS exports legacy-only state");
  auto s = sample();
  writeFirst(store, s);
  s.care->ageMinutes += 50;
  check(store.write(s).status == Status::Ok, "second checkpoint is available for TKPS");
  const auto mixedState = nvs();
  Bytes mixedBackup(saveExportSize());
  check(mixedBackup.size() == oldBackup.size() + 2 * (POKEMON_CHECKPOINT_BYTES + 10) &&
        saveExport(mixedBackup.data(), mixedBackup.size()) == mixedBackup.size() &&
        saveExport(mixedBackup.data(), mixedBackup.size() - 1) == 0,
        "TKPS sizes both complete optional blobs and refuses short export buffers");
  check(saveExport(mixedBackup.data(), mixedBackup.size()) == mixedBackup.size(),
        "a failed export is discarded before using the complete fixture");
  check(!saveImport(mixedBackup.data(), mixedBackup.size() - 7) && nvs() == mixedState,
        "truncated TKPS cannot modify the save");
  nvsFaults().failReads.insert(B);
  const char *key = nullptr;
  check(saveExportSize(&key) == 0 && key && !strcmp(key, B),
        "export fails visibly when a checkpoint cannot be read");
  nvsFaults().failReads.clear();
  nvsFaults().wrongBlobType.insert(B);
  check(saveExport(mixedBackup.data(), mixedBackup.size(), &key) == 0 && key && !strcmp(key, B),
        "a present wrong-type checkpoint cannot silently disappear from an export");
  nvsFaults().wrongBlobType.clear();
  check(saveExport(mixedBackup.data(), mixedBackup.size()) == mixedBackup.size(), "complete backup re-exports");
  check(saveImport(oldBackup.data(), oldBackup.size()) && nvs() == legacyState &&
        store.load(out).status == Status::Missing,
        "legacy import replaces the namespace without carrying over stale slots");
  check(saveImport(mixedBackup.data(), mixedBackup.size()) && nvs() == mixedState &&
        store.load(out).generation == 2 && sameSnapshot(out, s),
        "TKPS imports both slots byte for byte alongside divergent legacy scalars");
  nvs()[B][20] ^= 0x01;
  const auto damaged = nvs();
  check(saveExport(mixedBackup.data(), mixedBackup.size()) == mixedBackup.size() &&
        saveImport(oldBackup.data(), oldBackup.size()) &&
        saveImport(mixedBackup.data(), mixedBackup.size()) && nvs() == damaged,
        "TKPS preserves damaged checkpoint bytes for diagnosis and recovery");

  Pet live;
  live.begin();
  check(live.speciesId == 25 && live.ageMinutes == 224 && live.battleExp == 10 &&
        live.liveCollectionId == 0 && live.liveOrigin == 1,
        "production Pet boot keeps legacy authority even with checkpoint keys present");
  live.ageMinutes++;
  live.saveNow();
  check(nvs().at(A) == damaged.at(A) && nvs().at(B) == damaged.at(B),
        "production Pet save leaves both checkpoint keys untouched");
}

int main() {
  creationAndRecovery();
  invalidAndAmbiguous();
  rollover();
  faults();
  backup();
  return failures ? 1 : 0;
}
