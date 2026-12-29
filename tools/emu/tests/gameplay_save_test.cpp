#include "gameplay_save.h"
#include "portrait_pack.h"
namespace TrainerPicker {
  extern bool open,loaded,haveChoice,failed;
  extern uint16_t chosen,start;
}
#include "boot_authority.h"
#include "collection_migration.h"
#include "pokemon_record_wire.h"
#include "audio.h"
#include "device_settings.h"
#include "battle.h"
#include "i18n.h"
#include "pet.h"
#include "pedometer.h"
#include "rtcbat.h"
#include "TouchDrvCSTXXX.hpp"
#include "Arduino_GFX_Library.h"
#include "save.h"
#include "sdmon.h"
#include "trainers.h"
#include "wild.h"
#include <SD_MMC.h>
#include <filesystem>
#include <fstream>
#include <new>

uint32_t g_seed = 91;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
static uint32_t nowMs;
uint32_t millis() { return nowMs; }
static const char *command;
int FakeSerial::available() { return command != nullptr; }
String FakeSerial::readStringUntil(char) { return String(std::exchange(command, nullptr)); }
struct SimulatedRestart {};
static bool interceptRestart;
void FakeESP::restart() { if (interceptRestart) throw SimulatedRestart{}; std::abort(); }

extern Pet pet;
extern Combatant btlFoe, btlYou;
extern bool btlOver, btlCaptured, wildOffer, partyOpen, boxOpen, collectionOpen, releaseConfirm;
extern bool battleOpen, btlHard;
extern uint8_t btlFoeAt, btlTrainGain, gymRegion;
extern uint64_t btlCaptureId, collectionDetailId, collectionSwapId;
extern uint16_t collectionPageCount;
extern uint8_t partyDetail;
extern volatile bool gTouchIrq;
extern uint8_t boxSwapFrom;
extern PartyMon btlWildMon;
extern uint16_t btlExpGain;
void setup();
void loop();
void onTap(int16_t x, int16_t y);
void onSwipe(int dir);
void onSwipeV(int dir);
void render();
void handleTouch();
uint8_t uiCurrentScreen();
extern const char *const SCREEN_NAME[];
extern bool gymOpen, gymPick, lanOpen, menuOpen;
void uiGymActionRect(bool explore, int y, int *x, int *w, int *h);
void menuRowLabel(int i, char *out, size_t n);
void clockTap(int16_t x, int16_t y);
void startWildBattle(int16_t dex, uint8_t level);
void startTrainerBattle(uint8_t idx, bool hard);
void battleTap(int16_t x, int16_t y);
void partyTap(int16_t x, int16_t y);
void collectionTap(int16_t x, int16_t y);
void renderCollection();
void uiConfirmRects(int *, int *, int *, int *);
void openStorageBox();
bool transferBlocksStorageEdit();

using Status = SaveAuthorityStatus;
namespace fs = std::filesystem;
constexpr uint32_t ANCHOR = 1777777777;
constexpr uint64_t LIVE_ID = 0x1234000056780001ULL;
constexpr auto MATCHED = RecoveryProvenance::MatchedFixture;
static int failures;

static void check(bool ok, const char *message) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", message);
  if (!ok) ++failures;
}

static bool sameSnapshot(const PokemonSnapshot &a, const PokemonSnapshot &b) {
  uint8_t left[POKEMON_SNAPSHOT_BYTES], right[POKEMON_SNAPSHOT_BYTES];
  return snapshotEncode(a, left, sizeof(left)) == SnapshotStatus::Ok &&
         snapshotEncode(b, right, sizeof(right)) == SnapshotStatus::Ok &&
         !memcmp(left, right, sizeof(left));
}
#define need(condition) do { if (!(condition)) { \
  fprintf(stderr, "Fixture failure at line %d: %s\n", __LINE__, #condition); std::abort(); \
} } while (false)

struct Fixture {
  fs::path card;
  Fixture() {
    static unsigned serial;
    const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
    card = "gameplay-" + std::to_string(timestamp) + "-" + std::to_string(++serial);
    need(fs::create_directory(card));
    SimSd::root = card.string();
    SimSd::writeAttempts = 0;
    sdReady = true;
    sdBackupActive = false;
    nvs().clear();
    nvsFor(DEVICE_NAMESPACE).clear();
    nvsFaults().reset();
    nowMs = 10000;
    rtcSetEpoch(ANCHOR);
  }
  ~Fixture() {
    afterPersistentOperation = nullptr;
    SimSd::shortWrite = nullptr;
    SimSd::usedBytes = 0;
    SimSd::root.clear();
    fs::remove_all(card);
  }
};

struct Game {
  Pet pet;
  GameplayPersistence storage;
  bool boot(RecoveryProvenance provenance = MATCHED) {
    // Legacy fixture tests explicitly consent. All subsequent boots still
    // exercise the production automatic admission and recovery path.
    return provenance == MATCHED ? storage.beginNormal(pet, rtcReadVerifiedEpoch, true)
                                : storage.begin(pet, provenance, rtcReadVerifiedEpoch);
  }
  void advance(uint32_t ms, bool idle = false) {
    nowMs += ms;
    storage.refreshClock();
    pet.update(nowMs);
    storage.pump(idle);
  }
};

static SaveState committed(SaveAuthorityResult *refs = nullptr) {
  SaveAuthority reader;
  SaveState state;
  const auto result = reader.inspect({inspectSavedOwnership}, state, SaveAuthority::Inspection::Boot);
  need(result.status == Status::Committed);
  if (refs) *refs = result;
  return state;
}

static PokemonSnapshot partySnapshot(uint8_t slot) {
  PokemonSnapshot snapshot;
  need(OwnershipTransactions::readParty(slot, snapshot).committed());
  return snapshot;
}

static uint16_t logicalCollectionCount() {
  PokemonSnapshot rows[8];
  uint16_t count;
  bool more;
  need(OwnershipTransactions::listCollection(0, 8, rows, count, more).committed() && !more);
  return count;
}

static void prepareCaptureRoll() {
  btlFoe.hp = 1;
  const auto chance = wildCaptureChance(btlFoe.hp, btlFoe.maxHp, DEX_TBL[btlFoe.dex].rarity);
  for (uint32_t seed = 1; seed < 100; ++seed) {
    g_seed = seed;
    if (random(100) < chance) {
      g_seed = seed;
      return;
    }
  }
  need(false);
}

static void captureFromBattle(int16_t dex) {
  startWildBattle(dex, 9);
  prepareCaptureRoll();
  battleTap(300, 292);
}

static void legacy(bool egg = false, uint64_t id = LIVE_ID, bool starter = false) {
  Preferences prefs;
  need(prefs.begin("tamapoke"));
  prefs.putBool("init", true);
  prefs.putShort("dexn", egg ? -1 : 133);
  prefs.putUInt("age", egg ? 1 : 55);
  prefs.putUInt("bexp", egg ? 0 : 19);
  prefs.putUInt("seen", ANCHOR);
  prefs.putUChar("full", 58);
  prefs.putUChar("hyg", 42);
  prefs.putShort("eggT2", 252);
  prefs.putUChar("reg", 2);
  prefs.putUChar("crack", 2);
  prefs.putBool("eshy", true);
  prefs.putBool("stpk", starter);
  prefs.putString("tnam", "Test");
  prefs.putUShort("badg", 3);
  prefs.putUShort("tmedal", 22);
  prefs.putUShort("strk", 7);
  prefs.putUShort("bstrk", 7);
  if (!egg && id) {
    uint8_t bytes[8];
    for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = (uint8_t)(id >> (8 * i));
    prefs.putBytes("liveid", bytes, sizeof(bytes));
    prefs.putUChar("liveorg", 2);
  }
}

static void freshAndEgg() {
  Fixture fixture;
  Game game;
  nvsFaults().missingNamespace = true;
#if TAMAPOKE_PERSONAL_TEST
  need(game.boot());
#else
  need(game.storage.beginNormal(game.pet, rtcReadVerifiedEpoch));
  check(!game.storage.needsLegacyConsent(), "blank NVS and absent Collection start without legacy consent");
#endif
  auto first = committed();
  check(!strcmp(first.player.trainerName, "") && first.player.avatar == 0 &&
        first.player.economy.wallet == 0 && first.player.economy.steps == 0 &&
        party.count() == 0 && !first.pokemon && first.lifecycle.starterPick,
        "fresh boot installs player defaults, empty Party and starter egg before gameplay");
  check(game.pet.awaitingStarter() && game.pet.eggPeek() == first.lifecycle.eggTarget &&
        first.lifecycle.seenEpoch == ANCHOR && nvsFaults().blobWriteAttempts == 3 &&
        !nvsFaults().writeAttempts && !SimSd::writeAttempts, "new game writes one verified egg and no legacy fields");
  const auto beforeReboot = nvs();
  Game again;
  need(again.boot());
  check(nvs() == beforeReboot && again.pet.eggPeek() == game.pet.eggPeek(),
        "new game reboots without a second roll or write");
  again.pet.chooseStarter(1);
  again.pet.eggTap();
  again.pet.eggTap();
  check(committed().lifecycle.eggTaps == 0 && again.storage.pending(), "egg cracks coalesce in RAM");
  again.pet.eggTap();
  const auto hatch = committed();
  check(!again.pet.isEgg() && hatch.pokemon->id && hatch.pokemon->id == again.pet.liveCollectionId &&
        hatch.pokemon->dex == 1 && again.pet.isRegistered(1), "normal egg taps atomically hatch and register a stable identity");

  nvs().clear();
  legacy(true, 0, true);
  Game conversion;
  need(conversion.boot());
  const auto egg = committed().lifecycle;
  check(egg.eggTarget == 252 && egg.eggShiny && egg.eggAge == 1 && egg.eggTaps == 2 &&
        egg.starterPick, "legacy egg conversion preserves roll, cracks, age and starter flag");
  const auto image = nvs();
  Game reloaded;
  need(reloaded.boot());
  check(reloaded.pet.eggPeek() == 252 && reloaded.pet.eggIsShiny() && nvs() == image,
        "legacy egg reboots without rerolling");
  std::vector<uint8_t> tkps(saveExportSize());
  need(saveExport(tkps.data(), tkps.size()) == tkps.size());
  nvs().clear();
  need(saveImport(tkps.data(), tkps.size()));
  Game restored;
  need(restored.boot());
  check(nvs() == image && restored.pet.eggPeek() == 252 && restored.pet.eggCracks() == 2,
        "TKPS retains egg lifecycle and selected generation");
}

extern uint8_t homeSceneId(int);
static void mutationsAndBackup() {
  {
    Fixture sceneFixture;
    legacy();
    Game current;
    need(current.boot());
    Pet &active = current.pet;
    active.speciesId = 333;
    active.sleeping = active.frozen = false;
    active.fullness = active.joy = active.energy = active.hygiene = 100;
    active.ageMinutes = 45 * MINUTES_PER_LEVEL;
    need(homeSceneId(active.speciesId)==0 && active.canEvolveNow());
    active.evolve();
    check(active.speciesId==334 && homeSceneId(active.speciesId)==14,
          "Home updates Normal/Flying to Dragon/Flying after evolution");
    const uint8_t expected[18] = {0,3,1,6,2,5,7,8,9,10,11,12,4,13,14,15,16,17};
    for (int i=1; i<=DEX_COUNT; ++i) {
      need(DEX_TBL[i].type1<18 && DEX_TBL[i].biome<6);
      need(homeSceneId(i)==expected[DEX_TBL[i].type1]);
    }
    check(!homeSceneId(0) && !homeSceneId(-1) && !homeSceneId(DEX_COUNT+1),
          "All primary types map independently of battle biomes with safe egg fallback");
  }
  Fixture fixture;
  legacy();
  const auto scalars = nvs();
  Game game;
  need(game.boot());
  check(game.pet.liveCollectionId == LIVE_ID && game.pet.liveOrigin == 2 &&
        game.pet.ageMinutes == 55 && game.pet.battleExp == 19 && game.pet.badges == 3,
        "legacy Pokémon converts with stable identity, origin, separate time/EXP and badges");
  nvsFaults().reset();
  const auto baseline = nvs();
  game.pet.feedCandy();
  game.pet.feedBerry(game.pet.speciesId % 3);
  game.pet.clean();
  game.pet.caress();
  game.pet.trainStrength(40);
  game.pet.trainSpeed(30);
  game.pet.renameTrainer("Checkpoint");
  game.pet.rename("Care");
  check(nvs() == baseline && game.storage.pending(), "eight ordinary care, training and player actions coalesce");
  for (int frame = 0; frame < 3000; ++frame) game.advance(100, true);
  const auto first = committed();
  check(nvsFaults().blobWriteAttempts == 4 && first.pokemon->care->ageMinutes == 60 &&
        first.pokemon->care->hygiene == game.pet.hygiene && first.pokemon->care->bond == game.pet.bond &&
        first.pokemon->care->weight == game.pet.weight && first.pokemon->trAtk == game.pet.trAtk &&
        first.player.strHi == 40 && !strcmp(first.player.trainerName, "Checkpoint"),
        "5 minutes of frames and care write one intent, two members and one commit");
  for (int frame = 0; frame < 6600; ++frame) game.advance(100);
  check(nvsFaults().blobWriteAttempts == 7,
        "11 busy minutes add at most one bounded periodic transaction with one changed member");
  printf("PROFILE ordinary: 16 simulated minutes, 9600 frames, %zu blob writes, %zu legacy writes\n",
         nvsFaults().blobWriteAttempts, nvsFaults().writeAttempts);

  const auto age = game.pet.ageMinutes;
  const auto previousExp = game.pet.battleExp;
  need(game.pet.awardBattleExp(BATTLE_EXP_GYM_FIRST) == 60);
  check(game.pet.ageMinutes == age && game.pet.battleExp == previousExp + 60 &&
        game.pet.level() == 1 + (age + previousExp + 60) / 60, "critical battle EXP combines with time and leaves age intact");
  // Use a real pending offer to verify the accept/decline paths persist the
  // moveset and queue alongside the complete individual.
  game.pet.learnQCount = 2;
  need(game.pet.pendingLearnables(game.pet.learnQueue, 2) == 2);
  game.pet.acceptLearn(0);
  game.pet.declineLearn();
  SaveAuthorityResult refs;
  auto final = committed(&refs);
  check(!final.pokemon->care->learnQCount && final.pokemon->moves[0] == game.pet.moves[0] &&
        final.player.badges[0] == 3 && final.player.totalMedals >= 22,
        "move decisions commit promptly and subsequent Pokémon updates preserve player progress");
  const auto beforeFoe = nvs();
  Pet foe = game.pet;
  foe.dbgHatchAs(25, false);
  foe.feedCandy();
  foe.saveNow();
  check(nvs() == beforeFoe && !game.storage.pending(), "a copied battle Pet cannot dirty or save the live player");
  bool legacyUntouched = true;
  for (const auto &field : scalars) legacyUntouched &= nvs().at(field.first) == field.second;
  check(legacyUntouched && !nvsFaults().writeAttempts && !SimSd::writeAttempts,
        "checkpoint gameplay never writes legacy scalars or Collection");

  std::vector<uint8_t> tkps(saveExportSize());
  need(saveExport(tkps.data(), tkps.size()) == tkps.size());
  nvs().clear();
  need(saveImport(tkps.data(), tkps.size()));
  SaveAuthorityResult restoredRefs;
  committed(&restoredRefs);
  check(restoredRefs.authority.generation == refs.authority.generation &&
        restoredRefs.player.generation == refs.player.generation &&
        restoredRefs.pokemon.generation == refs.pokemon.generation && nvs() == beforeFoe,
        "TKPS round-trips the whole checkpoint image and its exact generation references");
  Game restore;
  need(restore.boot());
  check(restore.pet.liveCollectionId == LIVE_ID && restore.pet.ageMinutes == age &&
        restore.pet.battleExp == previousExp + 60 && restore.pet.bond == game.pet.bond &&
        !strcmp(restore.pet.trainerName, "Checkpoint"),
        "restored authority wins over stale legacy scalars");
  Game unknown;
  const auto before = nvs();
  check(!unknown.boot(RecoveryProvenance::Unknown) && nvs() == before,
        "an unattested NVS/SD pairing is blocked");
  const auto folder = fixture.card / "collection";
  need(fs::create_directory(folder));
  uint8_t pkm[POKEMON_SNAPSHOT_BYTES];
  need(snapshotEncode(*final.pokemon, pkm, sizeof(pkm)) == SnapshotStatus::Ok);
  {
    std::ofstream file(folder / "1234000056780001.pkm", std::ios::binary);
    file.write(reinterpret_cast<const char *>(pkm), sizeof(pkm));
    need(bool(file));
  }
  Game duplicate;
  check(!duplicate.boot() && duplicate.storage.result().status == Status::OwnershipConflict && nvs() == before,
        "an NVS image paired with an SD duplicate stays blocked even when supplied as a fixture");
}

struct Outage {};
static unsigned cutAt, operations;
static void cut(const char *, const char *) { if (++operations == cutAt) throw Outage{}; }
static GameplayPersistence *attemptNestedSave;
static bool nestedSaveRejected;
static void attemptReentry(const char *, const char *) {
  nestedSaveRejected &= !attemptNestedSave->saveNow();
}

static void faultsAndPowerLoss() {
  Fixture fixture;
  legacy();
  Game setup;
  need(setup.boot());
  const auto baseline = nvs();
  const auto baselineState = committed();
  for (cutAt = 1; cutAt <= 8; ++cutAt) {
    nvs() = baseline;
    nvsFaults().reset();
    Game game;
    need(game.boot());
    game.pet.clean();
    game.pet.renameTrainer("Next");
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { game.storage.saveNow(); } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    need(stopped);
    Game recovered;
    need(recovered.boot());
    const auto state = committed();
    const bool old = !strcmp(state.player.trainerName, "Test") &&
                     state.pokemon->care->hygiene == baselineState.pokemon->care->hygiene;
    const bool next = !strcmp(state.player.trainerName, "Next") && state.pokemon->care->hygiene == 100;
    check(old || next, "power cut during intent, both member writes or authority commit reboots coherently");
  }

  nvs() = baseline;
  nvsFaults().reset();
  Game failed;
  need(failed.boot());
  SaveAuthorityResult refs;
  committed(&refs);
  const char *oldPk = refs.pokemon.slot == 0 ? POKEMON_CHECKPOINT_KEY_A : POKEMON_CHECKPOINT_KEY_B;
  const char *newPk = refs.pokemon.slot == 0 ? POKEMON_CHECKPOINT_KEY_B : POKEMON_CHECKPOINT_KEY_A;
  const char *root = refs.authority.slot == 0 ? SAVE_AUTHORITY_KEY_A : SAVE_AUTHORITY_KEY_B;
  nvsFaults().failWrites.insert(newPk);
  failed.pet.clean();
  failed.pet.renameTrainer("Next");
  check(!failed.storage.saveNow() && !failed.storage.canMutate() && failed.storage.pending() &&
        nvs().at(oldPk) == baseline.at(oldPk) && nvs().at(root) == baseline.at(root),
        "failed member write preserves previous published references and suspends gameplay");
  const auto writes = nvsFaults().blobWriteAttempts;
  const auto joy = failed.pet.joy;
  for (int frame = 0; frame < 20000; ++frame) {
    failed.advance(100, true);
    failed.pet.caress();
  }
  check(writes == nvsFaults().blobWriteAttempts && failed.pet.joy == joy,
        "a failure freezes further mutations and retries across 20,000 frames");

  nowMs = 10000;
  rtcSetEpoch(ANCHOR);
  nvsFaults().reset();
  Game finished;
  need(finished.boot());
  check(finished.pet.hygiene == 100 && !strcmp(finished.pet.trainerName, "Next"),
        "reboot completes a recoverable member failure from staged bytes");
  finished.pet.feedCandy();
  nestedSaveRejected = true;
  attemptNestedSave = &finished.storage;
  afterPersistentOperation = attemptReentry;
  need(finished.storage.saveNow());
  afterPersistentOperation = nullptr;
  check(nestedSaveRejected, "coordinator rejects nested commits at every persistence boundary");
  const auto verified = nvs();
  Game powerLoss;
  need(powerLoss.boot());
  check(nvs() == verified && powerLoss.pet.weight == finished.pet.weight, "immediate power loss after verification reloads the new state");

  nvs() = baseline;
  nvsFaults().reset();
  Game torn;
  need(torn.boot());
  const char *intent = refs.authority.slot == 0 ? SAVE_AUTHORITY_KEY_B : SAVE_AUTHORITY_KEY_A;
  nvsFaults().shortBlobWrites[intent] = 11;
  torn.pet.clean();
  check(!torn.storage.saveNow() && torn.storage.generation() == refs.authority.generation,
        "short intent write leaves the verified generation selected in RAM");
  nvsFaults().reset();
  Game beforeIntent;
  need(beforeIntent.boot());
  check(beforeIntent.pet.hygiene == baselineState.pokemon->care->hygiene,
        "reboot after a torn intent restores the complete previous state");

  nvs() = baseline;
  Game lostReadback;
  need(lostReadback.boot());
  nvsFaults().loseReadback.insert(root);
  lostReadback.pet.clean();
  check(!lostReadback.storage.saveNow() && !lostReadback.storage.canMutate() &&
        lostReadback.storage.generation() == refs.authority.generation,
        "failed authority read-back keeps the acknowledged generation and suspends gameplay");
  nvsFaults().reset();
  Game readbackRecovered;
  need(readbackRecovered.boot());
  check(readbackRecovered.pet.hygiene == 100 && readbackRecovered.storage.generation() > refs.authority.generation,
        "reboot verifies an authority commit that reached storage before read-back failed");

  nvs() = baseline;
  Preferences journal;
  need(journal.begin("tamapoke"));
  need(journal.putBytes("xfer", "bad", 3) == 3);
  const auto ambiguous = nvs();
  Game blocked;
  check(!blocked.boot() && blocked.storage.result().status == Status::TransferInvalid &&
        nvs() == ambiguous && !SimSd::writeAttempts,
        "the experimental boot preserves an unresolved ownership journal without repair");

  nvs().clear();
  nvsFaults().reset();
  legacy(false, 0);
  cutAt = 2;
  operations = 0;
  afterPersistentOperation = cut;
  Game firstMigration;
  try { firstMigration.boot(); need(false); } catch (const Outage &) {}
  afterPersistentOperation = nullptr;
  const auto staged = nvs();
  Game secondMigration;
  need(secondMigration.boot());
  const auto firstId = secondMigration.pet.liveCollectionId;
  nvs() = staged;
  g_seed += 35;
  Game thirdMigration;
  need(thirdMigration.boot());
  check(firstId && firstId == thirdMigration.pet.liveCollectionId,
        "interrupted identity-less migration reuses its staged ID with different RNG");
}

static void offline() {
  Fixture fixture;
  legacy();
  Party bankFixture;
  bankFixture.begin();
  PartyMon banked;
  banked.dex = 25;
  banked.level = 20;
  bankFixture.replaceAt(0, banked);
  need(bankFixture.slots[0].dex == 25 && nvs().count("pmeta"));
  Game game;
  need(game.boot());
  game.advance(45000);
  game.pet.toggleLight();
  need(game.storage.saveNow());
  const auto previous = committed();
  const auto baseline = nvs();
  const auto anchor = previous.lifecycle.seenEpoch;
  need(previous.pokemon->care->activeTickMs == 45000);

  rtcSetEpoch(anchor - 30);
  Game rolledBack;
  need(rolledBack.boot());
  check(nvs() == baseline && rolledBack.pet.ageMinutes == 55, "rolled-back RTC cannot consume or replace the saved anchor");
  rtcSetEpoch(0);
  Game unavailable;
  need(unavailable.boot());
  check(nvs() == baseline && unavailable.pet.lastSeenEpoch == anchor, "unavailable RTC preserves the anchor and age");
  unavailable.advance(60000);
  need(unavailable.storage.saveNow());
  check(committed().lifecycle.seenEpoch == anchor && committed().lifecycle.anchorUncertain,
        "live progress saved without verified RTC keeps the prior anchor and records uncertainty");
  rtcSetEpoch(anchor + 3600);
  Game uncertain;
  need(uncertain.boot());
  check(uncertain.pet.ageMinutes == 56 && committed().lifecycle.seenEpoch == anchor + 3600,
        "a later verified RTC rebases uncertain live progress without inventing catch-up");
  nvs() = baseline;

  rtcSetEpoch(anchor + 119);
  Game belowThreshold;
  need(belowThreshold.boot());
  check(belowThreshold.pet.ageMinutes == 55 && committed().pokemon->care->activeTickMs == 45000,
        "the two-minute threshold leaves saved fractional progress intact");
  nvs() = baseline;
  rtcSetEpoch(anchor + 150);
  Game caughtUp;
  need(caughtUp.boot());
  const auto after = committed();
  check(after.lifecycle.seenEpoch == anchor + 150 && caughtUp.pet.ageMinutes == 58 &&
        after.pokemon->care->activeTickMs == 15000 && caughtUp.pet.battleExp == 19 &&
        caughtUp.pet.energy == 98 && caughtUp.pet.speciesId == 133,
        "offline applies sleep care, elapsed remainder, age and anchor atomically, with EXP and form intact");
  check(nvs().at("party") == baseline.at("party") && nvs().at("pmeta") == baseline.at("pmeta") &&
        party.slots[0].level == 20 && !SimSd::writeAttempts,
        "catch-up leaves banked Party levels and storage untouched");
  const auto once = nvs();
  Game reboot;
  need(reboot.boot());
  check(nvs() == once && reboot.pet.ageMinutes == 58, "repeated reboot cannot consume the same offline interval twice");

  nvs() = baseline;
  SaveAuthorityResult refs;
  committed(&refs);
  nvsFaults().failWrites.insert(refs.pokemon.slot == 0 ? POKEMON_CHECKPOINT_KEY_B : POKEMON_CHECKPOINT_KEY_A);
  Game interrupted;
  check(!interrupted.boot() && interrupted.pet.isEgg() && !interrupted.storage.ready() &&
        nvs().at(refs.authority.slot == 0 ? SAVE_AUTHORITY_KEY_A : SAVE_AUTHORITY_KEY_B) ==
        baseline.at(refs.authority.slot == 0 ? SAVE_AUTHORITY_KEY_A : SAVE_AUTHORITY_KEY_B),
        "failed offline catch-up exposes no candidate and preserves the previous commit and anchor");
  nvsFaults().reset();
  Game replayed;
  need(replayed.boot());
  check(replayed.pet.ageMinutes == 58 && committed().lifecycle.seenEpoch == anchor + 150,
        "reboot after incomplete offline catch-up verifies the staged interval once");

  nvs() = baseline;
  rtcSetEpoch(anchor + 30 * 24 * 3600);
  Game capped;
  need(capped.boot());
  check(capped.pet.ageMinutes == 55 + 14 * 24 * 60 && capped.pet.level() == MAX_LEVEL,
        "offline progression is capped at 14 days");

  nvs().clear();
  rtcSetEpoch(ANCHOR);
  legacy(true, 0);
  Game egg;
  need(egg.boot());
  egg.advance(30000);
  need(egg.storage.saveNow());
  const auto eggState = committed();
  rtcSetEpoch(eggState.lifecycle.seenEpoch + 120);
  Game hatch;
  need(hatch.boot());
  const auto baby = committed();
  check(baby.lifecycle.kind == ActiveKind::Pokemon && baby.pokemon->id &&
        baby.pokemon->dex == 252 && baby.pokemon->shiny && baby.pokemon->care->ageMinutes == 3 &&
        baby.pokemon->care->activeTickMs == 30000 && hatch.pet.isRegistered(252) &&
        baby.lifecycle.seenEpoch == eggState.lifecycle.seenEpoch + 120,
        "offline hatch commits the exact rolled egg, its new identity, player Dex and anchor together");
}

static void sketchGameplay() {
  Fixture fixture;
  gameplayFixtureProvenance = MATCHED;
  setup();
#if TAMAPOKE_PERSONAL_TEST
  if (gameplayPersistence.needsPersonalConsent()) {
    const auto before = nvs();
    command = "HYBRID START MATCHED";
    loop();
    need(!gameplayPersistence.ready() && nvs() == before);
    g_touchX = 100; g_touchY = 285; g_touchDown = true; gTouchIrq = true;
    nowMs += 30; loop();
    nowMs += 1000; loop();
    need(!gameplayPersistence.ready() && nvs() == before);
    nowMs += 1100; loop();
    g_touchDown = false; gTouchIrq = true;
    check(gameplayPersistence.canMutate(), "personal first start requires full on-device hold; serial cannot bypass");
  }
#endif
  need(gameplayPersistence.canMutate() && pet.awaitingStarter());
  onTap(233, 138);
  onTap(233, 145);
  need(!pet.awaitingStarter());
  pet.eggTap(); pet.eggTap(); pet.eggTap();
  need(!pet.isEgg());
  loop();
  check(wildScheduler.nextDue() > ANCHOR && committed().player.wildDueEpoch == wildScheduler.nextDue(),
        "real loop checkpoints the scheduled wild deadline");
  {
    // Feed a synthetic pack through the same bounded File reader as firmware.
    const auto directory = fixture.card / "mons";
    fs::create_directories(directory);
    const auto writes = SimSd::writeAttempts;
    uint8_t blob[668] = {'T','P','A','1',8,16,16,3,159,70,27,95};
    for (unsigned i=12; i<sizeof(blob); i+=82) blob[i] = 'A';
    const auto load = [&](size_t length) {
      std::ofstream file(directory / "portraits.bin", std::ios::binary);
      file.write((const char *)blob, length);
      file.close();
      portraits.read(SD_MMC.open("/mons/portraits.bin", FILE_READ));
    };
    load(sizeof(blob));
    need(portraits.valid && portraits.name(7)[0]=='A' && !portraits.pixel(7,255));
    load(sizeof(blob)-1);
    need(!portraits.valid);
    blob[667] ^= 1;
    load(sizeof(blob));
    check(!portraits.valid && SimSd::writeAttempts==writes,
          "Portrait reader accepts complete data, rejects short reads and CRC errors without writes");
  }
  extern bool playerOpen;
  extern uint8_t playerPage;
  playerOpen = true;
  playerPage = 0;
  const auto originalAvatar = committed().player.avatar;
  for (int tap=1; tap<=8; ++tap) {
    onTap(233,108);
    need(committed().player.avatar == (originalAvatar+tap)%8);
    if (tap == 5) {
      Game restarted;
      need(restarted.boot() && restarted.pet.avatar == (originalAvatar+5)%8);
    }
  }
  playerOpen = false;
  check(committed().player.avatar == originalAvatar, "Trainer Card saves all eight choices and wraps");

  {
    namespace pick = TrainerPicker;
    const auto unchanged = nvs();
    auto supply = [&](unsigned count, bool reverse) {
      std::vector<uint8_t> b(16+84*count);
      memcpy(b.data(),"TPA2",4); b[4]=count; b[5]=count>>8; b[6]=84; b[8]=16;
      for (unsigned i=0;i<count;++i) {
        auto row=b.data()+16+84*i;
        unsigned id=reverse?count-1-i:i;
        row[0]=id; row[1]=id>>8; row[2]='A';
      }
      uint32_t crc=~0u;
      for (size_t i=16;i<b.size();++i) {
        crc^=b[i]; for(int j=0;j<8;++j) crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
      }
      crc=~crc; memcpy(b.data()+12,&crc,4);
      std::ofstream out(fixture.card/"mons"/"portraits.bin",std::ios::binary);
      out.write((const char*)b.data(),b.size()); out.close();
      auto f=SD_MMC.open("/mons/portraits.bin",FILE_READ);
      need(TrainerLibrary::scan(f,&trainerLibrary));
      pick::loaded=false;
      playerOpen=true; onTap(233,108); need(pick::open);
    };
    supply(256,false);
    onTap(100,330); need(pick::start==176);
    onTap(102,140); need(!pick::open && pick::chosen==176);
    supply(1024,true);
    {
      TrainerRecord records[8];
      const auto before = SimSd::bytesRequested;
      need(readTrainerRows(1016,records,8));
      need(SimSd::bytesRequested-before==688);
      need(readTrainerRows(1023,records,1));
      need(SimSd::bytesRequested-before==788);
      need(!readTrainerRows(1017,records,8) && !readTrainerRows(0,records,9));
      need(SimSd::bytesRequested-before==788);
      check(true,"TPA2 last page 688 bytes, one record 100, out-of-range reads rejected");
    }
    need(pick::haveChoice && pick::chosen==176 && pick::start==840);
    nvsFaults().failWrites.insert("trainer_id"); onTap(102,140);
    need(pick::failed && pick::open && pick::chosen==176);
    nvsFaults().reset(); onTap(233,382);
    supply(8,false); need(!pick::haveChoice && pick::chosen==176);
    onTap(233,382); supply(256,false);
    need(pick::haveChoice && pick::chosen==176 && pick::start==176);
    onTap(233,382); playerOpen=false; trainerLibrary.count=0;
    pick::loaded=pick::haveChoice=false;
    check(unchanged==nvs() && committed().player.avatar==originalAvatar,
          "TPA2 tap, wrap, preference reload, reorder, removal, failed write and game save isolation");
  }

  const auto preBattle = nvs();
  const auto id = pet.liveCollectionId;
  nvsFaults().reset();
  pet.newEgg();
  check(!pet.reviveFrom(PartyMon{}, PartyIdentity{}) && pet.ceremony == CER_NONE &&
        pet.liveCollectionId == id && nvs() == preBattle, "uncoordinated egg replacement and legacy revival stay blocked");
  command = "WIPE";
  loop();
  check(nvs() == preBattle && transferBlocksStorageEdit(), "real loop rejects destructive console operations and Party/SD edits");

  startWildBattle(10, 1);
  btlFoe.hp = 1;
  onTap(130, 292);  // Fight
  onTap(130, 292);  // First move
  check(btlOver && btlExpGain == 25 && committed().pokemon->care->battleExp == 25,
        "real wild battle victory commits individual EXP before reporting the reward");
  onTap(233, 240);  // dismiss battle narration
  clockTap(70, 309);
  clockTap(290, 309);
  clockTap(385, 309);
  const auto language = gLang;
  audioRestoreSettings(true, 1); gLang = LANG_EN;
  check(deviceSettingsLoad() && !audioEnabled() && audioVolume() == 8 && gLang == language &&
        !nvsFaults().writeAttempts,
        "sound, volume and language restore from independent preferences without legacy writes");
  openStorageBox();
  loop();
  check(gameplayPersistence.canMutate() && !SimSd::writeAttempts,
        "storage navigation performs no writes");
  partyOpen = boxOpen = collectionOpen = false;

  startTrainerBattle(0, false);
  btlFoeAt = TRAINER_SETS[gymRegion].list[0].count - 1;
  btlFoe.hp = 1;
  battleTap(130, 292);
  battleTap(130, 292);
  const auto gym = committed();
  check(btlOver && btlTrainGain && btlExpGain == 60 && (gym.player.badges[0] & 1) &&
        gym.pokemon->care->battleExp == 85 &&
        (gym.pokemon->trAtk || gym.pokemon->trDef || gym.pokemon->trSpe),
        "a real gym victory commits its badge, first-win EXP and training together");
  const auto gymImage = nvs();
  battleTap(233, 240);
  battleTap(130, 292);
  check(nvs() == gymImage, "repeated gym acknowledgement cannot award the battle twice");

  const auto due = wildScheduler.nextDue();
  rtcSetEpoch(due);
  nowMs += 31000;
  loop();
  need(wildOffer && committed().player.wildDueEpoch > due);
  int yesTop, yesBottom, noTop, noBottom;
  uiConfirmRects(&yesTop, &yesBottom, &noTop, &noBottom);
  onTap(233, (yesTop + yesBottom) / 2);
  prepareCaptureRoll();
  nvsFaults().reset();
  onTap(300, 292);
  auto first = partySnapshot(0);
  PokemonSnapshot expected;
  need(initializeCaptureSnapshot(btlCaptureId, btlWildMon, expected) == SnapshotStatus::Ok);
  check(btlCaptured && btlOver && btlExpGain == 15 && sameSnapshot(first, expected) &&
        first.care->fullness == 80 && first.care->hygiene == 100 && !first.care->ageMinutes &&
        !logicalCollectionCount() && committed().pokemon->care->battleExp == 100,
        "the scheduled encounter captures its actual opponent into PARTY with complete known care and EXP");
  printf("PROFILE capture from clean base: %zu blob writes, %zu erase attempts, %zu SD mutations\n",
         nvsFaults().blobWriteAttempts, nvsFaults().writeAttempts, SimSd::writeAttempts);
  const auto captureImage = nvs();
  onTap(233, 240);
  onTap(300, 292);
  check(nvs() == captureImage && !nvs().count("party") && !nvs().count("pmeta") &&
        !nvs().count("xfer") && !nvs().count("fare"),
        "capture acknowledgement cannot mint another ID or bypass ownership with legacy writes");

  partyOpen = true;
  partyTap(100, 100);
  const auto beforeEdit = nvs();
  partyTap(100, 105);  // banked move row
  check(nvs() == beforeEdit && sameSnapshot(partySnapshot(0), first),
        "banked move rows cannot overwrite complete moves or care");
  partyTap(200, 350);  // deposit
  renderCollection();
  check(collectionPageCount == 1 && gameplayPersistence.partyProfile(0).empty(),
        "PARTY detail deposits a complete record into the logical Collection");
  collectionTap(100, 145);
  need(collectionDetailId == first.id);
  collectionTap(200, 350);  // withdraw
  renderCollection();
  check(collectionPageCount == 0 && sameSnapshot(partySnapshot(0), first),
        "Collection detail withdraws the same snapshot and hides PARTY-backed records");
  partyOpen = boxOpen = collectionOpen = false;

  for (uint8_t i = 1; i <= PARTY_SLOTS; ++i) {
    captureFromBattle(i + 10);
    need(btlCaptured);
    battleTap(233, 240);
  }
  const auto overflowId = btlCaptureId;
  const auto savedAge = pet.ageMinutes, savedExp = pet.battleExp;
  extern uint8_t btlSquadN, btlSquadAt, btlMenu, btlSwitchPage;
  extern Combatant btlSquad[];
  for (uint8_t level : {1,5,25,50,99,100}) {
    pet.ageMinutes = (level - 1) * MINUTES_PER_LEVEL;
    pet.battleExp = 0;
    startWildBattle(10, 7);
    check(btlYou.level == pet.level() && btlYou.base[SI_ATK] == pet.atkStat() &&
          btlFoe.level == 7 && btlSquadN == PARTY_SLOTS + 1,
          "wild combat stats use effective live level and include all Party slots");
  }
  memset(btlFoe.moves, 0, sizeof(btlFoe.moves));
  battleTap(130, 345);
  battleTap(325, 397);
  check(btlMenu == 2 && btlSwitchPage == 1, "second battle switch page opens");
  const auto last = btlSquad[6];
  battleTap(130, 345);
  check(btlSquadAt == 6 && btlYou.dex == last.dex && btlYou.level == last.level,
        "seventh combatant selectable with its own identity and level");
  battleTap(233, 240);
  battleTap(300, 345);
  pet.ageMinutes = savedAge; pet.battleExp = savedExp;
  PokemonSnapshot overflow;
  need(collection.readSnapshot(overflowId, overflow) == COLLECTION_OK);
  check(logicalCollectionCount() == 1 && overflow.care && overflow.dex == PARTY_SLOTS + 10 &&
        OwnershipTransactions::storedLocation(overflow) == OwnerLocation::Collection,
        "capture uses complete SD Collection overflow when PARTY is full");
  openStorageBox();
  renderCollection();
  collectionTap(100, 145);
  collectionTap(200, 350);
  need(collectionSwapId == overflow.id);
  partyTap(100, 100);
  check(!collectionSwapId && sameSnapshot(partySnapshot(0), overflow) &&
        OwnershipTransactions::storedLocation(first) == OwnerLocation::Collection,
        "full-PARTY exchange from the actual two-screen selection preserves both complete owners");

  openStorageBox();
  renderCollection();
  collectionTap(100, 145);
  collectionTap(315, 350);
  need(releaseConfirm);
  collectionTap(233, (yesTop + yesBottom) / 2);
  PokemonSnapshot removed;
  check(!collectionDetailId && !logicalCollectionCount() &&
        collection.readSnapshot(first.id, removed) == COLLECTION_NOT_FOUND,
        "confirmed Collection release removes the verified exact record");
  partyOpen = true;
  boxOpen = collectionOpen = false;
  partyTap(100, 100);
  partyTap(315, 350);
  need(releaseConfirm);
  partyTap(233, (yesTop + yesBottom) / 2);
  check(!partyDetail && gameplayPersistence.partyProfile(0).empty() &&
        collection.readSnapshot(overflow.id, removed) == COLLECTION_NOT_FOUND,
        "confirmed PARTY release clears both membership and its exact SD file");
  partyOpen = false;
}

static void bindSketchToFixture() {
  gameplayPersistence.~GameplayPersistence();
  new (&gameplayPersistence) GameplayPersistence;
  pet = Pet{};
  need(gameplayPersistence.begin(pet, MATCHED, rtcReadVerifiedEpoch));
}

static bool legacyKeysUntouched(const NvsStore &before) {
  for (const char *key : {"party", "pmeta", "box", "xfer", "fare", "bexp", "dexn", "liveid"}) {
    auto prior = before.find(key);
    auto after = nvs().find(key);
    if ((prior == before.end()) != (after == nvs().end())) return false;
    if (prior != before.end() && prior->second != after->second) return false;
  }
  return true;
}

static std::string shortCapturePath;
static void fillCardOnCreate(const char *operation, const char *key) {
  if (!strcmp(operation, "create")) {
    shortCapturePath = key;
    SimSd::shortWrite = shortCapturePath.c_str();
    SimSd::usedBytes = 65536;
  }
}

static void failJournalCleanup(const char *operation, const char *key) {
  if (!strcmp(operation, "commit") && !strcmp(key, OWNERSHIP_ROSTER_KEY))
    nvsFaults().failWrites.insert(OWNERSHIP_JOURNAL_KEY);
}

static void captureFailures() {
  {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    need(gameplayPersistence.saveNow());
    const auto base = nvs();
    const auto card = std::exchange(SimSd::root, "");
    captureFromBattle(25);
    check(!btlCaptured && !btlOver && !btlCaptureId && nvs() == base,
          "absent SD denies capture before spending a successful roll or writing ownership");
    SimSd::root = card;
    nvsFaults().failWrites.insert(OWNERSHIP_JOURNAL_KEY);
    captureFromBattle(25);
    check(!btlCaptured && !btlOver && !gameplayPersistence.canMutate() && nvs() == base,
          "NVS out of space at journal creation preserves the previous authority and denies capture");
    nvsFaults().reset();
    Game reboot;
    need(reboot.boot());
    check(reboot.pet.battleExp == 19 && !nvs().count(OWNERSHIP_ROSTER_KEY) && legacyKeysUntouched(base),
          "boot after pre-intent NVS failure exposes the complete previous state");
  }
  for (bool full : {true, false}) {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    const auto base = nvs();
    afterPersistentOperation = full ? fillCardOnCreate : failJournalCleanup;
    captureFromBattle(25);
    afterPersistentOperation = nullptr;
    const auto id = btlCaptureId;
    check(!btlCaptured && !btlOver && !gameplayPersistence.canMutate() && id &&
          pet.battleExp == 19 && nvs().count(OWNERSHIP_JOURNAL_KEY) &&
          (!full || strstr(gameplayPersistence.diagnostic(), "Free space")),
          full ? "full SD retains the exact staged catch without rewarding or acknowledging it"
               : "failed journal cleanup withholds acknowledgement after the durable commit");
    const auto writes = nvsFaults().blobWriteAttempts + nvsFaults().writeAttempts;
    for (int frame = 0; frame < 1000; ++frame) battleTap(300, 292);
    check(writes == nvsFaults().blobWriteAttempts + nvsFaults().writeAttempts,
          "suspended battle input cannot write in a retry loop");
    SimSd::shortWrite = nullptr;
    SimSd::usedBytes = 0;
    nvsFaults().reset();
    Game reboot;
    need(reboot.boot());
    check(reboot.pet.battleExp == 34 && partySnapshot(0).id == id &&
          !logicalCollectionCount() && !nvs().count(OWNERSHIP_JOURNAL_KEY) && legacyKeysUntouched(base),
          "reboot recovers the original ID and grants capture EXP exactly once");
    const auto settled = nvs();
    const auto card = std::exchange(SimSd::root, "");
    Game noCard;
    check(!noCard.boot() && nvs() == settled, "missing backing media blocks startup without rewriting authority");
    SimSd::root = card;
    const auto path = *fs::directory_iterator(fixture.card / "collection");
    std::ofstream(path.path(), std::ios::binary | std::ios::trunc) << "damaged";
    Game corruptCard;
    check(!corruptCard.boot() && nvs() == settled, "corrupt backing record never becomes an empty PARTY");
  }
}

static void capturePowerCuts() {
  unsigned count = 0;
  for (cutAt = 1; cutAt <= 40; ++cutAt) {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    pet.berryKnown = true;  // Capture EXP checks medals and updates the player-wide total.
    need(gameplayPersistence.saveNow());
    const auto baseline = committed();
    const auto before = nvs();
    nvsFaults().reset();
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { captureFromBattle(25); } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) {
      need(btlCaptured && count == operations);
      printf("PROFILE capture with medals: %u durable boundaries, %zu blob writes\n",
             count, nvsFaults().blobWriteAttempts);
      break;
    }
    ++count;
    const auto capturedId = btlCaptureId;
    need(capturedId && !btlCaptured);
    Game replay;
    need(replay.boot());
    const auto result = committed();
    const auto banked = partySnapshot(0);
    const auto settled = nvs();
    Game repeated;
    need(repeated.boot());
    check(result.pokemon->care->battleExp == baseline.pokemon->care->battleExp + 15 &&
          result.player.totalMedals > baseline.player.totalMedals &&
          replay.pet.medals == result.pokemon->medals && banked.id == capturedId &&
          !logicalCollectionCount() && nvs() == settled && legacyKeysUntouched(before),
          "cut at capture persistence boundary replays exactly one Pokémon, EXP and player medal grant");
  }
  need(count && count < 40);
}

static void gymPowerCuts() {
  unsigned count = 0;
  for (cutAt = 1; cutAt <= 12; ++cutAt) {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    gymRegion = 1;
    startTrainerBattle(0, false);
    btlFoeAt = TRAINER_SETS[gymRegion].list[0].count - 1;
    btlFoe.hp = 1;
    battleTap(130, 292);
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { battleTap(130, 292); } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) {
      need(btlOver && count == operations);
      break;
    }
    ++count;
    need(!btlOver);
    Game recovered;
    need(recovered.boot());
    const auto result = committed();
    const auto settled = nvs();
    Game repeated;
    need(repeated.boot());
    check(result.player.badges[gymRegion] == 1 && result.pokemon->care->battleExp == 79 &&
          result.player.economy.wallet == 100 + 5 * btlFoe.level &&
          (result.pokemon->trAtk || result.pokemon->trDef || result.pokemon->trSpe) && nvs() == settled,
          "gym settlement boundary replays badge, EXP and rolled training exactly once");
  }
  need(count == 8);
  gymRegion = 0;
}

static uint64_t seedCapture(Game &game, int16_t dex, uint64_t id) {
  PartyMon wild;
  wild.dex = dex;
  wild.level = 20;
  wild.ivHp = 17;
  wild.shiny = 1;
  uint16_t exp;
  need(game.storage.captureWild(wild, id, false, exp) && !exp);
  return id;
}

static void endingsAndActivation() {
  for (const auto ceremony : {Ending::Farewell, Ending::Release, Ending::Runaway, Ending::None}) {
    Fixture fixture;
    legacy();
    Game game;
    need(game.boot());
    game.pet.rename("Keeper");
    game.pet.feedBerry(game.pet.speciesId % 3);
    game.pet.ageMinutes = 125;
    game.pet.learnQCount = game.pet.pendingLearnables(game.pet.learnQueue, 2);
    need(game.storage.saveNow());
    const auto outgoing = *committed().pokemon;
    switch (ceremony) {
      case Ending::Farewell: game.pet.startFarewell(); break;
      case Ending::Release: game.pet.release(); break;
      case Ending::Runaway: game.pet.startRunaway(); break;
      case Ending::None: game.pet.startRetire(); break;  // The young pet retires early.
    }
    check(game.storage.endingInProgress() && nvs().count(OWNERSHIP_JOURNAL_KEY) &&
          game.pet.liveCollectionId == outgoing.id && !game.storage.canMutate(),
          "ending durably stages its egg and exact outgoing individual before the ceremony proceeds");
    game.advance(CEREMONY_MS + 1);
    const auto egg = committed().lifecycle;
    const auto expected = ceremony == Ending::None ? Ending::Release : ceremony;
    const bool banks = ceremony == Ending::Farewell || ceremony == Ending::Release;
    check(game.pet.isEgg() && game.storage.canMutate() && egg.lastEnd == expected &&
          egg.eggEvoPenalty == (ceremony == Ending::None ? EVO_PENALTY_LEVELS : 0) &&
          !nvs().count(OWNERSHIP_JOURNAL_KEY),
          "ending publishes one correctly rewarded or penalized egg after verification");
    PokemonSnapshot stored;
    const auto sd = collection.readSnapshot(outgoing.id, stored);
    check(banks ? sd == COLLECTION_OK && sameSnapshot(partySnapshot(0), outgoing)
                : sd == COLLECTION_NOT_FOUND && game.storage.partyProfile(0).empty(),
          banks ? "farewell and voluntary release preserve the full outgoing v2 snapshot in PARTY"
                : "runaway and early retirement discard without creating a banked record");
    if (!banks) continue;
    const auto eggImage = nvs();
    check(game.storage.activate(outgoing.id, 0).status == Status::OwnershipConfirmationRequired &&
          game.pet.isEgg() && nvs() == eggImage,
          "default activation request preserves the egg with no writes");
    Game rejection;
    need(rejection.boot());
    check(rejection.pet.eggPeek() == egg.eggTarget && rejection.pet.eggIsShiny() == egg.eggShiny &&
          rejection.pet.isEgg() && !nvs().count(OWNERSHIP_JOURNAL_KEY),
          "boot after rejecting confirmation preserves the same egg");
    rtcSetEpoch(ANCHOR + 28 * 24 * 3600);
    const auto source = ceremony == Ending::Farewell ? uint8_t{0} : OWNERSHIP_COLLECTION;
    if (source == OWNERSHIP_COLLECTION)
      need(game.storage.editStorage(OwnershipOperation::Deposit, 0).committed());
    need(game.storage.activate(outgoing.id, source, true).committed());
    const auto restored = committed();
    check(sameSnapshot(*restored.pokemon, outgoing) && restored.lifecycle.seenEpoch >= ANCHOR + 28 * 24 * 3600 &&
          collection.readSnapshot(outgoing.id, stored) == COLLECTION_NOT_FOUND,
          "confirmed activation from PARTY or Collection restores age, EXP and pending care after weeks stored");
    Game activated;
    need(activated.boot());
    check(!activated.pet.isEgg() && activated.pet.liveCollectionId == outgoing.id,
          "a committed activation cannot revive the abandoned egg on reboot");
  }

  Fixture fixture;
  legacy();
  Game game;
  need(game.boot());
  for (uint8_t slot = 0; slot < PARTY_SLOTS; ++slot) seedCapture(game, 25, 101 + slot);
  const auto outgoing = *committed().pokemon;
  game.pet.startFarewell();
  game.advance(CEREMONY_MS + 1);
  PokemonSnapshot overflow;
  need(collection.readSnapshot(outgoing.id, overflow) == COLLECTION_OK);
  check(sameSnapshot(outgoing, overflow) && logicalCollectionCount() == 1 &&
        OwnershipTransactions::storedLocation(overflow) == OwnerLocation::Collection,
        "farewell with full PARTY banks its complete outgoing snapshot in Collection");
  need(game.storage.activate(outgoing.id, OWNERSHIP_COLLECTION, true).committed());
  const auto swappedIn = partySnapshot(0);
  need(game.storage.activate(swappedIn.id, 0).committed());
  check(game.pet.speciesId==swappedIn.dex && homeSceneId(game.pet.speciesId)==homeSceneId(swappedIn.dex),
        "Home uses the newly activated Party identity");
  check(sameSnapshot(*committed().pokemon, swappedIn) && sameSnapshot(partySnapshot(0), outgoing),
        "ordinary active activation exchanges exact identities and care with the selected PARTY slot");
}

static void focusSlot(uint8_t slot) {
  partyOpen = true;
  boxOpen = collectionOpen = releaseConfirm = false;
  partyDetail = boxSwapFrom = 0;
  partyTap(100 + (slot % 2) * 155, 100 + (slot / 2) * 76);
  partyTap(125, 355);
}

static void confirmFocus(bool yes) {
  int yesTop, yesBottom, noTop, noBottom;
  uiConfirmRects(&yesTop, &yesBottom, &noTop, &noBottom);
  partyTap(233, yes ? (yesTop + yesBottom) / 2 : (noTop + noBottom) / 2);
}

static void focusSwitching() {
  {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    const auto before = nvs();
    focusSlot(0);
    confirmFocus(true);
    check(nvs() == before && pet.liveCollectionId == LIVE_ID,
          "empty PARTY slot has no focus action");
    for (uint8_t slot = 0; slot < PARTY_SLOTS; ++slot) {
      captureFromBattle(25 + slot);
      need(btlCaptured);
      battleTap(233, 240);
    }
    pet.rename("Keeper");
    pet.ageMinutes = 125;
    pet.learnQCount = pet.pendingLearnables(pet.learnQueue, 2);
    nowMs += 3500;
    need(gameplayPersistence.saveNow());
    const auto original = *committed().pokemon;
    const auto other = partySnapshot(0);
    focusSlot(0);
    confirmFocus(true);
    check(!partyOpen && sameSnapshot(*committed().pokemon, other) && sameSnapshot(partySnapshot(0), original),
          "RAISE THIS ONE exchanges complete individuals with a full PARTY");

    nowMs += 6 * PET_TICK_MS;
    rtcSetEpoch(ANCHOR + 360);
    pet.update(nowMs);
    need(gameplayPersistence.saveNow());
    const auto raised = *committed().pokemon;
    focusSlot(0);
    confirmFocus(true);
    bindSketchToFixture();
    check(pet.liveCollectionId == original.id && sameSnapshot(*committed().pokemon, original) &&
          sameSnapshot(partySnapshot(0), raised) && raised.care->ageMinutes == other.care->ageMinutes + 6,
          "raising the original again and rebooting preserve its history and fractional minute without stored aging");
  }
  {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    pet.release();
    nowMs += CEREMONY_MS + 1;
    pet.update(nowMs);
    need(pet.isEgg() && !pet.awaitingStarter());
    const auto egg = committed().lifecycle;
    const auto image = nvs();
    focusSlot(0);
    confirmFocus(false);
    check(pet.isEgg() && pet.eggPeek() == egg.eggTarget && nvs() == image,
          "canceling PARTY focus leaves the exact egg and journal untouched");
    focusSlot(0);
    const auto card = std::exchange(SimSd::root, "");
    confirmFocus(true);
    check(pet.isEgg() && nvs() == image && gameplayPersistence.canMutate(),
          "card removal after confirmation opens blocks focus before writes");
    SimSd::root = card;
    need(collection.inspectBootStorage() == COLLECTION_OK);

    focusSlot(0);
    pet.eggTap(); pet.eggTap(); pet.eggTap();
    const auto hatched = pet.liveCollectionId;
    need(hatched && !pet.isEgg());
    confirmFocus(true);
    check(pet.liveCollectionId == hatched && partySnapshot(0).id == LIVE_ID,
          "stale egg confirmation cannot replace a newly hatched Pokémon");

    focusSlot(0);
    const auto selection = partySnapshot(0);
    const auto path = *fs::directory_iterator(fixture.card / "collection");
    const auto beforeDamage = nvs();
    {
      std::ofstream damage(path.path(), std::ios::binary | std::ios::trunc);
      damage << "BROKEN";
    }
    confirmFocus(true);
    check(pet.liveCollectionId == hatched && nvs() == beforeDamage && selection.id != hatched,
          "corrupt selected snapshot prevents focus and preserves checkpoint evidence");
  }

  unsigned count = 0;
  for (cutAt = 1; cutAt <= 30; ++cutAt) {
    Fixture fixture;
    legacy();
    bindSketchToFixture();
    captureFromBattle(25);
    need(btlCaptured);
    battleTap(233, 240);
    const auto original = *committed().pokemon;
    const auto selected = partySnapshot(0);
    focusSlot(0);
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { confirmFocus(true); } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) {
      need(count == operations && pet.liveCollectionId == selected.id);
      printf("PROFILE PARTY focus exchange: %u durable boundaries\n", count);
      break;
    }
    ++count;
    bindSketchToFixture();
    const auto live = *committed().pokemon;
    const auto banked = partySnapshot(0);
    const auto settled = nvs();
    bindSketchToFixture();
    const bool before = sameSnapshot(live, original) && sameSnapshot(banked, selected);
    const bool after = sameSnapshot(live, selected) && sameSnapshot(banked, original);
    check((before || after) && pet.liveCollectionId == live.id && nvs() == settled && !logicalCollectionCount(),
          "cut in PARTY focus settles exactly one active and one stored original across repeated reboot");
  }
  need(count && count < 30);
}

static void lifecyclePowerCuts() {
  unsigned count = 0;
  for (cutAt = 1; cutAt <= 40; ++cutAt) {
    Fixture fixture;
    legacy();
    Game game;
    need(game.boot());
    const auto out = *committed().pokemon;
    nvsFaults().reset();
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try {
      game.pet.startFarewell();
      game.advance(CEREMONY_MS + 1);
    } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) {
      need(count == operations && game.pet.isEgg());
      printf("PROFILE farewell including anchor rebase: %u durable boundaries, %zu blob writes, %zu erase attempts\n",
             count, nvsFaults().blobWriteAttempts, nvsFaults().writeAttempts);
      break;
    }
    ++count;
    const bool endingAccepted = nvs().count(OWNERSHIP_JOURNAL_KEY) || nvs().count(OWNERSHIP_ROSTER_KEY);
    Game recovered;
    need(recovered.boot());
    if (!endingAccepted) {
      check(!recovered.pet.isEgg() && sameSnapshot(*committed().pokemon, out) && !logicalCollectionCount(),
            "cut before staging the ending preserves the complete active Pokémon");
      continue;
    }
    const auto egg = committed().lifecycle;
    const auto settled = nvs();
    Game repeated;
    need(repeated.boot());
    check(recovered.pet.isEgg() && repeated.pet.eggPeek() == egg.eggTarget && nvs() == settled &&
          sameSnapshot(partySnapshot(0), out) && !logicalCollectionCount(),
          "cut before or after the new-egg commit recovers one egg and one outgoing owner");
  }
  need(count && count < 40);

  Fixture fixture;
  legacy();
  Game game;
  need(game.boot());
  game.pet.release();
  need(game.storage.endingInProgress());
  const auto staged = nvs();
  const auto card = std::exchange(SimSd::root, "");
  game.advance(CEREMONY_MS + 1);
  check(!game.storage.canMutate() && !game.pet.isEgg() && nvs() == staged,
        "SD removal during the ceremony preserves the durable ending and its preselected egg");
  SimSd::root = card;
  Game reboot;
  need(reboot.boot());
  check(reboot.pet.isEgg() && partySnapshot(0).id == LIVE_ID,
        "restoring paired SD resumes the same release without a downgrade");
}

static void activationAndReleasePowerCuts() {
  for (bool activate : {true, false}) {
    unsigned count = 0;
    for (cutAt = 1; cutAt <= 24; ++cutAt) {
      Fixture fixture;
      legacy();
      Game game;
      need(game.boot());
      seedCapture(game, 25, 101);
      if (activate) {
        game.pet.release();
        game.advance(CEREMONY_MS + 1);
        need(game.pet.isEgg() && game.storage.saveNow());
      }
      const auto target = partySnapshot(0);
      operations = 0;
      afterPersistentOperation = cut;
      bool stopped = false;
      try {
        const auto result = activate ? game.storage.activate(target.id, 0, true)
          : game.storage.editStorage(OwnershipOperation::RemoveParty, 0);
        need(result.committed());
      } catch (const Outage &) { stopped = true; }
      afterPersistentOperation = nullptr;
      if (!stopped) {
        need(count == operations);
        printf("PROFILE %s: %u durable boundaries\n", activate ? "confirmed egg activation" : "PARTY release", count);
        break;
      }
      ++count;
      Game recovered;
      need(recovered.boot());
      const auto result = committed();
      const auto settled = nvs();
      Game repeated;
      need(repeated.boot());
      PokemonSnapshot removed;
      check(!recovered.pet.isEgg() && recovered.storage.partyProfile(0).empty() &&
            (activate ? sameSnapshot(*result.pokemon, target) : result.pokemon->id == LIVE_ID) &&
            collection.readSnapshot(target.id, removed) == COLLECTION_NOT_FOUND && nvs() == settled &&
            !nvs().count(OWNERSHIP_JOURNAL_KEY),
            activate ? "confirmed egg abandonment and activation replay the same authoritative individual"
                     : "confirmed PARTY removal replays SD cleanup without affecting ACTIVE");
    }
    need(count && count < 24);
  }
}

#include "farm_cases.inc"

static void martAndBag() {
  StepDetector walk, vibration, idle;
  unsigned walked = 0, spikes = 0, noise = 0;
  for (uint32_t ms = 30; ms < 3000; ms += 30) {
    walked += walk.sample(ms, 0, 0, ms >= 600 && (ms - 600) % 450 < 60 ? 1.65f : 1.0f);
    spikes += vibration.sample(ms, 0, 0, ms % 90 < 30 ? 1.90f : 0.90f);
    noise += idle.sample(ms, 0, 0, 1.0f + static_cast<int>(ms % 7 - 3) * 0.02f);
  }
  check(walked == 6 && !spikes && !noise, "step filter credits walking cadence and rejects idle noise and fast vibration");

  Fixture fixture;
  legacy();
  bindSketchToFixture();
  const auto preSteps = nvs();
  check(gameplayPersistence.playerEconomy().bag[IT_POKEBALL] == 5 &&
        gameplayPersistence.playerEconomy().bag[IT_POTION] == 3,
        "legacy player gets one starter inventory through the TPPL v1 projection");
  for (int i = 0; i < 50; ++i) gameplayPersistence.recordSteps(240);
  check(nvs() == preSteps && gameplayPersistence.pending() && gameplayPersistence.playerEconomy().wallet == 12000,
        "12,000 credited steps are coalesced in RAM without per-step writes");
  need(gameplayPersistence.saveNow());
  check(committed().player.economy.steps == 12000 &&
        nvs().at(PLAYER_CHECKPOINT_KEY_A) == preSteps.at(PLAYER_CHECKPOINT_KEY_A) &&
        nvs().at(PLAYER_CHECKPOINT_KEY_B).size() == PLAYER_CHECKPOINT_V2_BYTES,
        "first economy save keeps the preceding v1 player generation and publishes the v2 member");

  partyOpen = boxOpen = collectionOpen = false;
  onSwipe(1);
  onSwipe(1);         // HOME -> BATTLES -> MART
  onTap(355, 375);    // next page: Super, Hyper, Full Heal, Protein
  onTap(233, 322);
  int yesTop, yesBottom, noTop, noBottom;
  uiConfirmRects(&yesTop, &yesBottom, &noTop, &noBottom);
  onTap(233, (yesTop + yesBottom) / 2);
  check(committed().player.economy.wallet == 2200 && committed().player.economy.bag[IT_PROTEIN] == 1,
        "Mart confirmation charges the Squithy price and adds one item in one checkpoint");
  onTap(318, 100);    // field BAG tab
  const auto beforeTraining = committed().pokemon->trAtk;
  onTap(233, 266);    // third owned item: Protein
  check(committed().pokemon->trAtk == beforeTraining + 5 && !committed().player.economy.bag[IT_PROTEIN],
        "field BAG applies the vitamin and its debit together using the existing training cap");
  onTap(233, 409);
  onSwipe(-1); // Battles -> Home
  check(!gameplayPersistence.buyItem(IT_MASTERBALL), "Master Balls are excluded from the shop");

  startWildBattle(25, 1);
  btlYou.hp = btlYou.maxHp - 10;
  memset(btlFoe.moves, 0, sizeof(btlFoe.moves));
  battleTap(233, 408);  // battle BAG
  onTap(233, 216);     // second owned item: Potion
  check(btlYou.hp == btlYou.maxHp && committed().player.economy.bag[IT_POTION] == 2,
        "battle BAG restores HP and debits the same inventory");
  battleTap(233, 240);
  prepareCaptureRoll();
  battleTap(233, 408);
  onTap(233, 168);  // owned Poke Ball
  const auto after = committed().player.economy;
  check(btlCaptured && after.bag[IT_POKEBALL] == 4 && partySnapshot(0).id == btlCaptureId,
        "battle BAG catch publishes one owned Pokémon and the ball debit together");
  battleTap(233, 240);
  focusSlot(0);
  confirmFocus(true);
  bindSketchToFixture();
  check(gameplayPersistence.playerEconomy() == after && pet.speciesId == 25,
        "wallet, totals and BAG are independent of focus and survive a reboot");
}

static void battleEconomyRegression() {
  Fixture fixture;
  legacy();
  bindSketchToFixture();
  const auto before = gameplayPersistence.playerEconomy();
  startWildBattle(25, 1);
  btlFoe.moves[0] = MV_TACKLE;
  for (uint8_t i=1;i<MOVE_SLOTS;++i) btlFoe.moves[i]=0;
  const auto hp = btlYou.hp;
  const auto chance = wildCaptureChance(btlFoe.hp,btlFoe.maxHp,DEX_TBL[btlFoe.dex].rarity);
  for (uint32_t seed=1;seed<1000;++seed) {
    g_seed=seed;
    if (random(100)>=chance) { g_seed=seed; break; }
  }
  battleTap(233,408);
  onTap(233,168);
  check(!btlCaptured && gameplayPersistence.playerEconomy().bag[IT_POKEBALL] == before.bag[IT_POKEBALL]-1 &&
        gameplayPersistence.playerEconomy().wallet == before.wallet && btlYou.hp < hp,
        "failed ball consumes inventory and opponent action without paying money");
  battleTap(233,240); battleTap(300,345);
  startWildBattle(10,1);
  btlFoe.hp=1;
  memset(btlFoe.moves,0,sizeof(btlFoe.moves));
  btlYou.moves[0]=MV_TACKLE;
  battleTap(130,292); battleTap(130,292);
  check(btlOver && gameplayPersistence.playerEconomy().wallet==before.wallet+12,
        "wild victory credits exact award independently of steps");
  const auto settled=nvs();
  render(); render(); battleTap(233,240); battleTap(130,292);
  check(nvs()==settled,"result render and acknowledgement cannot repeat payout");
  bindSketchToFixture();
  check(gameplayPersistence.playerEconomy().wallet==before.wallet+12,
        "wild reward survives verified reboot");

  pet.ageMinutes=MINUTES_PER_LEVEL-1; pet.battleExp=0;
  startWildBattle(10,7);
  const auto damage=uint16_t(3);
  btlYou.hp=btlYou.maxHp-damage;
  btlYou.stage[SI_ATK]=2;
  btlYou.ailment=AIL_PARA;
  nowMs+=PET_TICK_MS+1; loop();
  check(pet.level()==2 && btlYou.level==2 && btlYou.base[SI_ATK]==pet.atkStat() &&
        btlYou.hp==btlYou.maxHp-damage && btlYou.stage[SI_ATK]==2 &&
        btlYou.ailment==AIL_PARA && btlFoe.level==7,
        "time-based level-up refreshes combat stats without resetting battle damage or effects");
  battleTap(300,345);
}

static void economyPowerCuts() {
  unsigned purchaseCuts = 0;
  for (cutAt = 1; cutAt <= 14; ++cutAt) {
    Fixture fixture;
    legacy();
    Game game;
    need(game.boot());
    game.storage.recordSteps(250);
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { need(game.storage.buyItem(IT_POKEBALL)); } catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) { need(purchaseCuts == operations); break; }
    ++purchaseCuts;
    Game recovered;
    need(recovered.boot());
    const auto &p = recovered.storage.playerEconomy();
    const auto image = nvs();
    Game repeated;
    need(repeated.boot());
    check(((p.steps == 0 && p.wallet == 0 && p.bag[IT_POKEBALL] == 5) ||
           (p.steps == 250 && p.wallet == 50 && p.bag[IT_POKEBALL] == 6)) &&
          nvs() == image && repeated.storage.playerEconomy() == p,
          "interrupted v1-to-v2 Mart purchase settles once or leaves the complete prior player");
  }
  need(purchaseCuts && purchaseCuts < 14);
  printf("PROFILE Mart purchase: %u durable boundaries\n", purchaseCuts);

  unsigned captureCuts = 0;
  for (cutAt = 1; cutAt <= 28; ++cutAt) {
    Fixture fixture;
    legacy();
    Game game;
    need(game.boot());
    PartyMon wild{};
    wild.dex = 25;
    wild.level = 7;
    uint16_t exp = 0;
    uint64_t id = 0;
    operations = 0;
    afterPersistentOperation = cut;
    bool stopped = false;
    try { need(game.storage.captureWild(wild, id, false, exp, IT_POKEBALL)); }
    catch (const Outage &) { stopped = true; }
    afterPersistentOperation = nullptr;
    if (!stopped) { need(captureCuts == operations && !exp); break; }
    ++captureCuts;
    Game recovered;
    need(recovered.boot());
    const auto count = recovered.storage.playerEconomy().bag[IT_POKEBALL];
    const bool hasCatch = !recovered.storage.partyProfile(0).empty();
    const auto settled = nvs();
    Game repeated;
    need(repeated.boot());
    check((hasCatch ? count == 4 && partySnapshot(0).id == id : count == 5) &&
          recovered.pet.liveCollectionId == LIVE_ID && recovered.pet.battleExp == 19 &&
          nvs() == settled && !logicalCollectionCount(),
          "interrupted zero-EXP catch never duplicates the Pokémon or charges the ball separately");
  }
  need(captureCuts && captureCuts < 28);
  printf("PROFILE paid capture: %u durable boundaries\n", captureCuts);
}

static void writeSpriteFixture(const fs::path &card, int16_t dex) {
  // A single valid 1x1 PMD idle frame for the installed-art path.
  const uint8_t bytes[] = {'T', 'P', 'K', '2', 1, 1, 0, 0xff, 0xff, 0, 1, 1, 1, 60, 0, 0};
  char name[16];
  snprintf(name, sizeof(name), "p%03d.bin", dex);
  std::ofstream file(card / "mons" / name, std::ios::binary);
  file.write(reinterpret_cast<const char *>(bytes), sizeof(bytes));
  need(file.good());
}

static void openExploreScreen() {
  partyOpen = boxOpen = collectionOpen = false;
  gymOpen = gymPick = true;
  onTap(301, 358);
}

static void exploreGameplay() {
  Fixture fixture;
  legacy(true);
  bindSketchToFixture();
  partyOpen = boxOpen = collectionOpen = false;
  const auto egg = committed().lifecycle;
  const auto beforeArt = nvs();
  openExploreScreen();
  onTap(351, 147);
  onTap(351, 147);  // Hoenn, even on an SD card without /mons.
  onTap(233, 324);
  int16_t evolutions[EEVEE_EVO_COUNT];
  check(!battleOpen && !sdSpeciesArtwork(1) && !fs::exists(fixture.card / "mons") &&
        pet.isEgg() && pet.eggPeek() == egg.eggTarget && pet.eggIsShiny() == egg.eggShiny &&
        nvs() == beforeArt && pet.eeveeOptions(evolutions) == EEVEE_EVO_COUNT,
        "empty art card preserves the waiting egg and offers every Eevee branch");
  for (uint8_t region = 0; region < REGION_COUNT; ++region)
    need(regionAvailable(region));
  onTap(233, 412);
  pet.eggTap();
  need(!pet.isEgg() && pet.speciesId == egg.eggTarget);
  const auto before = committed();
  const auto deadline = wildScheduler.nextDue();
  const auto level = pet.level();
  for (uint8_t region = 0; region < REGION_ALL; ++region) {
    std::set<int16_t> pool;
    for (unsigned i = 0; i < 500; ++i) pool.insert(pet.rollInRegion(region, R_COMUN));
    check(pool.size() > 4, "seeded eligible encounter pool exceeds four species");
  }

  openExploreScreen();
  onTap(307, 235);  // Hard
  onTap(233, 324);
  need(battleOpen);
  const auto beforeRender = nvs();
  render();
  check(btlHard && btlFoe.level >= level + 3 && regionOfDex(btlFoe.dex) == 2 &&
        !sdSpeciesArtwork(btlFoe.dex) && pet.region == before.player.region &&
        battleOpen && nvs() == beforeRender,
        "Explore renders a Hoenn opponent without art and leaves saved state unchanged");
  btlFoe.hp = 1;
  btlYou.moves[0] = MV_TACKLE;
  memset(btlFoe.moves, 0, sizeof(btlFoe.moves));
  onTap(130, 292);
  onTap(130, 292);
  const auto won = committed();
  unsigned drops = 0;
  bool distinct = true;
  for (uint8_t item = 1; item < ITEM_COUNT; ++item) {
    const auto added = won.player.economy.bag[item] - before.player.economy.bag[item];
    distinct &= added == 0 || added == 1;
    drops += added;
  }
  check(btlOver && btlExpGain == battleExpReward(BATTLE_EXP_WILD_NORMAL) && distinct && drops >= 2 && drops <= 3 &&
        won.pokemon->care->battleExp == before.pokemon->care->battleExp + btlExpGain &&
        won.player.economy.wallet == before.player.economy.wallet + 10 + 2 * btlFoe.level &&
        wildScheduler.nextDue() == deadline,
        "Explore win saves EXP and unique weighted BAG rewards without consuming the scheduled deadline");
  onTap(233, 240);
  need(!battleOpen);

  openExploreScreen();
  onTap(156, 235);  // Easy
  onTap(233, 324);
  need(battleOpen && !btlHard);
  const auto old = nvs();
  const auto card = std::exchange(SimSd::root, "");
  onTap(300, 292);
  check(!btlCaptured && nvs() == old, "SD removal after Explore battle starts blocks the capture and ball debit");
  SimSd::root = card;
  onTap(233, 241);
  prepareCaptureRoll();
  onTap(300, 292);
  need(btlCaptured);
  const auto caught = partySnapshot(0);
  const auto after = committed();
  check(regionOfDex(caught.dex) == 2 && caught.care && caught.id == btlCaptureId &&
        after.player.economy.bag[IT_POKEBALL] + 1 == won.player.economy.bag[IT_POKEBALL] &&
        after.player.wildDueEpoch == deadline, "Explore capture commits the same shared ball debit and complete PARTY snapshot");
  onTap(233, 240);

  std::vector<uint8_t> backup(saveExportSize());
  need(backup.size() && saveExport(backup.data(), backup.size()) == backup.size());
  nvs().clear();
  need(saveImport(backup.data(), backup.size()));
  Game restored;
  need(restored.boot());
  check(restored.storage.playerEconomy() == after.player.economy &&
        sameSnapshot(*committed().pokemon, *after.pokemon) && sameSnapshot(partySnapshot(0), caught),
        "an exported v2-economy TKPS imports with its paired SD inventory and resumes the exact game");

  // Installing compatible files remains optional and detection stays accurate.
  need(fs::create_directory(fixture.card / "mons"));
  for (uint8_t i = 0; i < 3; ++i) writeSpriteFixture(fixture.card, sdRegionProbe(2, i));
  writeSpriteFixture(fixture.card, sdRegionProbe(1, 0));
  const auto beforeScan = nvs();
  sdScanRegionArt(false);
  check(sdSpeciesArtwork(sdRegionProbe(2, 1)) && sdSpeciesArtwork(sdRegionProbe(1, 0)) && !sdSpeciesArtwork(sdRegionProbe(1, 1)) &&
        regionAvailable(1) && nvs() == beforeScan,
        "complete and partial packs are detected without locking regions or writing saves");
  // The formerly missed partial catalogs: Hoenn, Sinnoh, Kalos and Alola.
  // Pick a single eligible evolved sprite in each, not a completeness probe.
  for (uint8_t r : {2, 3, 5, 6}) {
    int16_t installed = REGIONS[r].lo;
    while (DEX_TBL[installed].rarity != R_EVO) ++installed;
    need(installed <= REGIONS[r].hi);
    writeSpriteFixture(fixture.card, installed);
    const auto selected = pet.rollInRegion(r, R_EVO, sdSpeciesArtwork);
    check(regionOfDex(selected) == r && DEX_TBL[selected].rarity == R_EVO &&
          sdSpeciesArtwork(selected), "partial catalog prefers valid art within the evolved tier");
    char name[16];
    snprintf(name, sizeof(name), "p%03d.bin", installed);
    std::ofstream truncated(fixture.card / "mons" / name, std::ios::binary | std::ios::trunc);
    truncated << "TPK2";
    truncated.close();
    check(!sdSpeciesArtwork(installed) &&
          DEX_TBL[pet.rollInRegion(r, R_EVO, sdSpeciesArtwork)].rarity == R_EVO,
          "corrupt artwork is ignored without downgrading the tier");
  }
  check(nvs() == beforeScan, "partial and corrupt art inspection leaves NVS untouched");
  PokemonSnapshot mismatch = caught;
  mismatch.id ^= 0x90000000UL;
  uint8_t snapshot[POKEMON_SNAPSHOT_BYTES];
  need(snapshotEncode(mismatch, snapshot, sizeof(snapshot)) == SnapshotStatus::Ok);
  char name[26];
  snprintf(name, sizeof(name), "%016llx.pkm", static_cast<unsigned long long>(mismatch.id));
  {
    std::ofstream unrelated(fixture.card / "collection" / name, std::ios::binary);
    unrelated.write(reinterpret_cast<const char *>(snapshot), sizeof(snapshot));
    need(unrelated.good());
  }
  const auto dry = nvs();
  Game wrongPair;
  check(!wrongPair.boot() && nvs() == dry,
        "a structurally valid but mismatched SD inventory cannot boot the restored roster or alter NVS");
}

static void boxGameplay() {
  Fixture fixture;
  legacy();
  bindSketchToFixture();
  partyOpen = boxOpen = collectionOpen = false;
  boxSwapFrom = partyDetail = 0;
  captureFromBattle(25);
  need(btlCaptured);
  onTap(233, 240);
  const auto parked = partySnapshot(0);
  gymOpen = gymPick = false;
  onSwipe(-1);
  onTap(100, 100);
  onTap(224, 355); // TO BOX
  renderCollection();
  check(collectionOpen && collectionPageCount == 1 && logicalCollectionCount() == 1 &&
        gameplayPersistence.partyProfile(0).empty(), "PARTY deposits its exact member into the Box view");

  rtcSetEpoch(ANCHOR + 30 * 86400UL);
  bindSketchToFixture();
  PokemonSnapshot frozen;
  need(collection.readSnapshot(parked.id, frozen) == COLLECTION_OK);
  check(sameSnapshot(frozen, parked) && pet.ageMinutes > 55,
        "Box residents retain their original care and age while the active Pokémon catches up");
  onTap(100, 145);
  onTap(200, 350); // withdraw to PARTY
  check(sameSnapshot(partySnapshot(0), parked) && !logicalCollectionCount(),
        "Box withdrawal restores the same PARTY ID without a second copy");
  partyOpen = boxOpen = collectionOpen = false;

  pet.release();
  nowMs += CEREMONY_MS + 1;
  pet.update(nowMs);
  need(pet.isEgg());
  focusSlot(0);
  confirmFocus(true);
  bindSketchToFixture();
  check(pet.liveCollectionId == parked.id && sameSnapshot(*committed().pokemon, parked),
        "explicit PARTY confirmation can replace an egg and preserves the selected Box member after reboot");
}

static void economyAndLegacyLimits() {
  Fixture fixture;
  legacy();
  need(collection.begin() == COLLECTION_OK);
  PartyMon profile{};
  profile.dex = 25;
  profile.level = 17;
  constexpr uint64_t v1Id = 0x98765ULL;
  bool created = false;
  need(collection.ensure(v1Id, COLLECTION_RAISED, profile, created) == COLLECTION_OK && created);
  Game game;
  need(game.boot());
  const auto old = nvs();
  PokemonSnapshot stored;
  check(game.storage.activate(v1Id, OWNERSHIP_COLLECTION).sd == COLLECTION_UNSUPPORTED_VERSION &&
        nvs() == old && collection.readSnapshot(v1Id, stored) == COLLECTION_OK &&
        !stored.care && stored.legacyLevel == profile.level,
        "migration preserves a v1 Collection record and refuses to invent its historical care for activation");

  auto state = committed();
  auto &economy = state.player.economy;
  economy.steps = UINT32_MAX - 1;
  economy.wallet = WALLET_CAP - 1;
  economy.bag[IT_POKEBALL] = BAG_STACK_MAX;
  economy.bag[IT_PROTEIN] = 1;
  state.pokemon->trAtk = game.pet.trainingCapAtk();
  SaveAuthority authority;
  const OwnershipProbe owners{inspectSavedOwnership};
  need(authority.stageChange(owners, state).status == Status::Prepared);
  need(authority.resume(owners).status == Status::Committed);
  Game reload;
  need(reload.boot());
  uint16_t exp=0, money=0;
  ItemKey drops[3]={};
  need(reload.storage.settleWildWin(false,false,false,100,exp,money,drops));
  check(money==1 && !exp && reload.storage.playerEconomy().wallet==WALLET_CAP &&
        reload.storage.playerEconomy().steps==UINT32_MAX-1,
        "victory clamps payout to the remaining wallet capacity");
  need(reload.storage.settleWildWin(false,false,false,100,exp,money,drops));
  check(!money && reload.storage.playerEconomy().wallet==WALLET_CAP,
        "victory at the wallet cap cannot overflow");
  const auto cap = nvs();
  reload.storage.recordSteps(3);
  check(reload.storage.playerEconomy().steps == UINT32_MAX && reload.storage.playerEconomy().wallet == WALLET_CAP &&
        !reload.storage.buyItem(IT_POKEBALL) && !reload.storage.useTrainingItem(IT_PROTEIN) &&
        reload.storage.playerEconomy().bag[IT_PROTEIN] == 1 && nvs() == cap,
        "step and wallet counters saturate and a capped stack or training stat consumes nothing");
}

// Exact TPM1/TPH1 v1 wire format emitted by coworker a9939df. These
// fixtures exercise the real sketch storage/conversion path, never a codec stub.
static void migrationFile(const char *name, std::vector<uint8_t> bytes) {
  using namespace PokemonRecordWire;
  put32(bytes.data()+8,0);
  uint32_t crc=0xffffffffu;
  for (uint8_t byte : bytes) {
    crc^=byte;
    for (int bit=0;bit<8;++bit) crc=(crc>>1)^(0xedb88320u & (uint32_t)-(int32_t)(crc&1));
  }
  put32(bytes.data()+8,~crc);
  fs::create_directories(SimSd::root+"/collection/migration");
  std::ofstream file(SimSd::root+"/collection/migration/"+name,std::ios::binary);
  file.write((const char *)bytes.data(),bytes.size());
  need(bool(file));
}

static void retainedBoxUpgrades() {
  using namespace PokemonRecordWire;
  for (int scenario=0;scenario<18;++scenario) {
    Fixture fixture;
    legacy();
    need(collection.begin()==COLLECTION_OK);
    PartyMon box[BOX_SLOTS];
    box[2].dex=25;box[2].level=17;box[2].ivAtk=16;box[2].ivDef=17;
    box[2].ivSpe=18;box[2].ivHp=19;
    auto fingerprint=collectionLegacyFingerprint(box[2]);
    auto id=collectionLegacyId(2,fingerprint);
    if (scenario==14) { // Unknown shorter Box layout; only PARTY predates moves.
      std::vector<uint8_t> old(BOX_SLOTS*offsetof(PartyMon,moves));
      for (size_t i=0;i<BOX_SLOTS;++i)
        memcpy(old.data()+i*offsetof(PartyMon,moves),&box[i],offsetof(PartyMon,moves));
      nvs()["box"]=old;
    } else nvs()["box"]={ (uint8_t *)box,(uint8_t *)box+sizeof(box) };
    if (scenario!=0 && scenario!=1) {
      bool created=false;
      need(collection.ensure(id,COLLECTION_RAISED,box[2],created)==COLLECTION_OK && created);
    }
    std::vector<uint8_t> marker(32),handoff(16);
    memcpy(marker.data(),"TPM1",4);put16(marker.data()+4,1);put16(marker.data()+6,32);
    marker[12]=2;marker[13]=2;put64(marker.data()+16,fingerprint);put64(marker.data()+24,id);
    memcpy(handoff.data(),"TPH1",4);put16(handoff.data()+4,1);put16(handoff.data()+6,16);
    if (scenario!=0) migrationFile("box02.mig",marker);
    if (scenario>=3) migrationFile("handoff.done",handoff);
    const char *reason=nullptr;
    switch (scenario) {
      case 0: reason="populated original Box with empty SD blocks without copying";break;
      case 1: reason="completed slot without SD or handoff blocks without recreating";break;
      case 2: reason="fully copied original Box without handoff remains blocked";break;
      case 3: break; // Completed coworker handoff with retained Box.
      case 4: // Released after completed handoff.
        need(collection.remove(id)==COLLECTION_OK);break;
      case 5: { // Withdrawn with TPI1 identity; same historical profile.
        party.~Party();new (&party) Party();party.begin();
        need(party.commitTransferSlot(0,box[2],{id,partyMonFingerprint(box[2]),COLLECTION_RAISED}));
        need(collection.remove(id)==COLLECTION_OK);break;
      }
      case 6: marker[13]=1;migrationFile("box02.mig",marker);reason="partial migration blocks";break;
      case 7: {
        std::fstream f(SimSd::root+"/collection/migration/box02.mig",std::ios::binary|std::ios::in|std::ios::out);
        f.seekp(8);f.put(0);reason="corrupt migration CRC blocks";break;
      }
      case 8: put64(marker.data()+24,id+1);migrationFile("box02.mig",marker);reason="conflicting stable ID blocks";break;
      case 9: {
        auto changed=box[2];++changed.level;
        need(collection.update(id,COLLECTION_RAISED,changed)==COLLECTION_OK);
        reason="valid CRC with changed SD record bytes blocks";break;
      }
      case 10: put16(handoff.data()+4,2);migrationFile("handoff.done",handoff);reason="unsupported handoff version blocks";break;
      case 11: sdReady=false;reason="removed SD blocks";break;
      case 12: migrationFile("handoff.new",handoff);reason="interrupted handoff blocks";break;
      case 13: put16(marker.data()+4,2);migrationFile("box02.mig",marker);reason="unsupported marker version blocks";break;
      case 14: reason="unsupported shorter Box stride blocks without guessing";break;
      case 15:
        need(collection.update(id,COLLECTION_CAUGHT,box[2])==COLLECTION_OK);
        reason="matching profile under wrong origin blocks";break;
      case 16:
      case 17: {
        char name[48];snprintf(name,sizeof(name),"/collection/%016llx.pkm",(unsigned long long)id);
        uint8_t raw[COLLECTION_RECORD_BYTES];
        need(collectionEncode({id,COLLECTION_RAISED,box[2]},raw)==COLLECTION_OK);
        if (scenario==16) raw[12]^=1;
        else {
          raw[53]='X'; // last nickname byte is normalized by the historical decoder
          put32(raw+12,recordCrc(raw,sizeof(raw)));
        }
        std::ofstream file(SimSd::root+name,std::ios::binary);
        file.write((const char *)raw,sizeof(raw));
        reason=scenario==16?"SD record CRC corruption blocks":"CRC-valid noncanonical historical bytes block";break;
      }
    }
    const auto before=nvs();
    SimSd::writeAttempts=0;nvsFaults().reset();
    Game game;
    bool ready=game.boot();
    if (reason) {
      check(!ready && nvs()==before && !SimSd::writeAttempts,reason);
      if (scenario==11) {
        sdReady=true;collection=SdCollection{};
        Game restored;
        check(restored.boot() && nvs().at("box")==before.at("box"),"restored matched SD permits conversion and preserves Box");
      }
      continue;
    }
    need(ready);
    check(nvs().at("box")==before.at("box") && !SimSd::writeAttempts,
          "completed coworker handoff converts with original Box bytes and SD unchanged");
    Game rebooted;
    need(rebooted.boot());
    PokemonSnapshot stored;
    if (scenario==4 || scenario==5) {
      check(collection.readSnapshot(id,stored)==COLLECTION_NOT_FOUND && !SimSd::writeAttempts,
            "released or withdrawn handoff record stays absent across conversion and reboot");
    } else {
      check(collection.readSnapshot(id,stored)==COLLECTION_OK && !stored.care && stored.legacyLevel==17 &&
            rebooted.storage.activate(id,OWNERSHIP_COLLECTION).sd==COLLECTION_UNSUPPORTED_VERSION &&
            rebooted.storage.canMutate(),"migrated v1 remains frozen/read-only while complete hybrid gameplay stays available");
    }
  }
}

static void actualCoworkerUpgrades() {
  const char *root=std::getenv("TAMAPOKE_COWORKER_FIXTURES");
  if (!root) return;
  for (const char *kind : {"original","migrated","withdrawn","released"}) {
    Fixture fixture;
    const auto pair=fs::path(root)/kind;
    fs::copy(pair/"sd",fixture.card,fs::copy_options::recursive|fs::copy_options::overwrite_existing);
    std::ifstream input(pair/"nvs.tkps",std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input),{}};
    need(saveImport(bytes.data(),bytes.size()));
    const auto before=nvs();
    collection=SdCollection{};SimSd::writeAttempts=0;
    Game game;
    const bool ready=game.boot();
    if (!strcmp(kind,"original")) {
      check(!ready && nvs()==before && !SimSd::writeAttempts,
            "actual original populated NVS Box fixture blocks without storage mutations");
      continue;
    }
    need(ready);
    check(nvs().at("box")==before.at("box") && !SimSd::writeAttempts &&
          game.pet.speciesId==133 && game.pet.fullness==58,
          "actual coworker migration/withdrawal/release fixture converts with Box and SD intact");
    Game rebooted;
    check(rebooted.boot() && nvs().at("box")==before.at("box") && !SimSd::writeAttempts,
          "actual coworker pair reboots under hybrid without replaying retained Box");
  }
}

static void personalIsolation() {
#if TAMAPOKE_PERSONAL_TEST
  Fixture fixture;
  // Deliberately use original storage names; fixture routing must not rewrite
  // these adjacent literals. Both namespaces coexist in the emulator.
  auto &original = nvsFor("tama" "poke");
  for (const char *key : {"party", "pmeta", "box", "svcp_a", "svcp_b", "plcp_a", "pkcp_a",
                          "xfer", "fare", "own_tx", "own_roster", "init"})
    original[key] = {0x12, 0x34, 0x56};
  const auto prior = original;
  const auto oldFolder = fixture.card / ("collec" "tion");
  fs::create_directories(oldFolder / "migration");
  for (const char *file : {"0000000000000001.pkm", "0000000000000002.new", "migration/handoff.new"}) {
    std::ofstream output(oldFolder / file, std::ios::binary);
    output << "preserve original save and incomplete journals";
  }
  auto oldIntact = [&]() {
    bool intact = original == prior;
    for (const char *file : {"0000000000000001.pkm", "0000000000000002.new", "migration/handoff.new"}) {
      std::ifstream input(oldFolder / file, std::ios::binary);
      const std::string bytes{std::istreambuf_iterator<char>(input), {}};
      intact &= bytes == "preserve original save and incomplete journals";
    }
    return intact;
  };
  GameplayPersistence awaiting;
  Pet fresh;
  nvsFaults().reset();
  check(!awaiting.beginNormal(fresh, rtcReadVerifiedEpoch) && awaiting.needsPersonalConsent() &&
        nvs().empty() && !nvsFaults().writeAttempts && !nvsFaults().blobWriteAttempts &&
        !nvsFaults().writeOpens && !SimSd::writeAttempts && oldIntact(),
        "isolated fresh admission ignores original corrupt saves and performs zero writes before consent");
  need(awaiting.beginNormal(fresh, rtcReadVerifiedEpoch, true));
  fresh.chooseStarter(1);
  fresh.eggTap(); fresh.eggTap(); fresh.eggTap();
  need(awaiting.saveNow());
  const auto durable = nvs();
  for (int boot = 0; boot < 4; ++boot) {
    GameplayPersistence reboot;
    Pet restored;
    check(reboot.beginNormal(restored, rtcReadVerifiedEpoch) && restored.liveCollectionId == fresh.liveCollectionId &&
          nvs() == durable && oldIntact(), "personal reboot resumes without consent and preserves original namespace/card records");
  }
  Game game;
  need(game.boot());
  PartyMon wild;
  wild.dex = 25; wild.level = 9;
  uint64_t id = 0; uint16_t exp = 0;
  need(game.storage.captureWild(wild, id, false, exp));
  need(game.storage.editStorage(OwnershipOperation::Deposit, 0).committed());
  need(game.storage.editStorage(OwnershipOperation::Withdraw, 0, id).committed());
  check(oldIntact() && fs::exists(fixture.card / "tp-personal1") &&
        OwnershipTransactions::inspectStorage().committed(),
        "personal capture/deposit/withdraw use isolated SD directory and preserve original migration artifacts");
  sdReady = false;
  GameplayPersistence missing;
  Pet blocked;
  const auto before = nvs();
  check(!missing.beginNormal(blocked, rtcReadVerifiedEpoch) && nvs() == before && oldIntact(),
        "missing SD does not reset the personal game or touch the original save");
  sdReady = true;
  nvs().clear();
  // Isolated files left behind without their authority must block fresh setup.
  GameplayPersistence orphan;
  check(!orphan.beginNormal(blocked, rtcReadVerifiedEpoch, true) && nvs().empty() && oldIntact(),
        "orphan personal Collection never becomes an implicit reset or a duplicate fresh game");
  {
    Fixture interrupted;
    GameplayPersistence initial;
    Pet egg;
    operations = 0; cutAt = 1; afterPersistentOperation = cut;
    try { initial.beginNormal(egg, rtcReadVerifiedEpoch, true); need(false); }
    catch (const Outage &) {}
    afterPersistentOperation = nullptr;
    GameplayPersistence resume;
    Pet restored;
    check(resume.beginNormal(restored, rtcReadVerifiedEpoch) && restored.awaitingStarter() && original == prior,
          "interrupted confirmed personal initialization replays its durable intent without repeat consent or old-save writes");
  }
  {
    Fixture full;
    nvsFaults().failWrites.insert(SAVE_AUTHORITY_KEY_A);
    GameplayPersistence initial;
    Pet egg;
    check(!initial.beginNormal(egg, rtcReadVerifiedEpoch, true) && original == prior && nvs().empty(),
          "personal NVS write failure blocks instead of erasing original namespace or inventing a save");
  }
  original.clear();
#endif
}

// Synthetic alternatives for the reported status/key, NOT a captured device image.
static void pmetaBlockDiagnostics() {
  Fixture fixture;
  legacy();
  Party writer;
  writer.begin();
  PartyMon mon;
  mon.dex = 25;
  mon.level = 17;
  need(writer.add(mon));
  const auto valid = nvs();
  Party::SavedRoster roster;
  Party::RosterDiagnostic detail;
  need(!Party::readSavedRoster(roster, &detail));
  const auto identity = roster.identities[0].id;
  check(identity && !strcmp(detail.reason, "ok"), "valid legacy Party/TPI1 retains its verified identity");
  nvs().erase("bexp");
  Game absentExp;
  check(absentExp.boot() && absentExp.pet.battleExp == 0 &&
        nvs().at("party") == valid.at("party") && nvs().at("pmeta") == valid.at("pmeta"),
        "genuinely absent legacy EXP uses existing zero default and is distinct from pmeta ownership failure");
  nvs() = valid;

  auto blocked = [&](const char *reason, int slot) {
    const auto before = nvs();
    nvsFaults().writeAttempts = nvsFaults().blobWriteAttempts = nvsFaults().writeOpens = 0;
    SimSd::writeAttempts = 0;
    const char *key = Party::readSavedRoster(roster, &detail);
    check(key && !strcmp(key, "pmeta") && !strcmp(detail.reason, reason) && detail.slot == slot,
          "pmeta failure identifies the exact validation and slot");
    Party::reportSavedRoster();
    SaveAuthority authority;
    const auto recovery = authority.replay({MATCHED, ANCHOR});
    check(recovery.authority.status == Status::OwnershipUnknown && recovery.authority.key &&
          !strcmp(recovery.authority.key, "pmeta") && !recovery.state,
          "synthetic failure reproduces status=15 key=pmeta without exposing a playable state");
    GameplayPersistence boot;
    Pet candidate;
    check(!boot.beginNormal(candidate, rtcReadVerifiedEpoch, true) && !boot.canMutate() &&
          nvs() == before && !nvsFaults().writeAttempts && !nvsFaults().blobWriteAttempts &&
          !nvsFaults().writeOpens && !SimSd::writeAttempts,
          "diagnostics/replay/normal boot preserve every NVS byte and attempt no NVS or SD writes");
  };
  nvs().at("pmeta")[0] ^= 1;
  blocked("metadata-magic", -1);
  nvs() = valid;
  nvs().at("pmeta")[8] ^= 1;
  blocked("metadata-crc", -1);
  nvs() = valid;
  nvs().at("pmeta")[4] = 2;
  blocked("metadata-version", -1);
  nvs() = valid;
  nvs().at("pmeta").resize(12);
  blocked("metadata-length", -1);
  nvs() = valid;
  nvs().at("pmeta").resize(152);
  blocked("metadata-length", -1);
  nvs() = valid;
  nvs().erase("pmeta");
  blocked("metadata-absent-for-populated-party", 0);
  nvs() = valid;
  nvsFaults().wrongBlobType.insert("pmeta");
  blocked("metadata-read-or-type", -1);
  nvsFaults().wrongBlobType.clear();
  nvsFaults().failReads.insert("pmeta");
  blocked("metadata-read-or-type", -1);
  nvsFaults().failReads.clear();

  // The real legacy save order can persist Party before the metadata update.
  // Without a transaction proving the replacement, an unchanged ID is no proof.
  nvs() = valid;
  writer.slots[0].level++;
  nvsFaults().failWrites.insert("pmeta");
  writer.save();
  nvsFaults().failWrites.clear();
  blocked("slot-fingerprint", 0);
  check(detail.storedFingerprint != detail.actualFingerprint,
        "interrupted ordinary Party/pmeta save reports the two conflicting fingerprints");

  nvs() = valid;
  Game converted;
  need(converted.boot());
  Party::SavedRoster after;
  need(!Party::readSavedRoster(after));
  check(after.identities[0].id == identity && after.slots[0].level == mon.level,
        "conversion preserves existing Party identity and profile");
  const auto committedImage = nvs();
  Game reboot;
  check(reboot.boot() && nvs() == committedImage && !SimSd::writeAttempts,
        "valid checkpoint with retained legacy metadata reboots without duplicates or rewrites");
  nvs().at("party")[2] ^= 1; // stale metadata beside valid hybrid checkpoints
  blocked("slot-fingerprint", 0);
}

static void normalBootAdmission() {
  Fixture fixture;
  legacy();
  const auto before = nvs();
  GameplayPersistence conversion;
  Pet candidate;
  check(!conversion.beginNormal(candidate, rtcReadVerifiedEpoch) && conversion.needsLegacyConsent() &&
        nvs() == before && !SimSd::writeAttempts,
        "normal boot requires on-device legacy consent without writing storage");
  need(conversion.beginNormal(candidate, rtcReadVerifiedEpoch, true));
  const auto saved = nvs();
  for (int i = 0; i < 4; ++i) {
    GameplayPersistence reboot;
    Pet restored;
    check(reboot.beginNormal(restored, rtcReadVerifiedEpoch) && !reboot.needsLegacyConsent() &&
          restored.liveCollectionId == LIVE_ID && restored.fullness == 58 && nvs() == saved,
          "committed legacy conversion automatically restores on repeated normal boots");
  }
  sdReady = false;
  GameplayPersistence missing;
  Pet blocked;
  check(!missing.beginNormal(blocked, rtcReadVerifiedEpoch) && nvs() == saved && !SimSd::writeAttempts,
        "normal boot without SD cannot initialize a replacement save");
  sdReady = true;
  nvs().clear();
  legacy(false, 0);
  GameplayPersistence interrupted;
  Pet migrating;
  operations = 0; cutAt = 2;
  afterPersistentOperation = cut;
  try { interrupted.beginNormal(migrating, rtcReadVerifiedEpoch, true); need(false); }
  catch (const Outage &) {}
  afterPersistentOperation = nullptr;
  GameplayPersistence resumed;
  Pet restored;
  check(resumed.beginNormal(restored, rtcReadVerifiedEpoch) && restored.liveCollectionId &&
        !resumed.needsLegacyConsent(),
        "durable migration intent records consent and resumes after reset without asking again");
  for (const char *key : {SAVE_AUTHORITY_KEY_A, SAVE_AUTHORITY_KEY_B})
    if (nvs().count(key)) nvs().at(key)[0] ^= 1;
  const auto corrupt = nvs();
  GameplayPersistence invalid;
  Pet invalidPet;
  check(!invalid.beginNormal(invalidPet, rtcReadVerifiedEpoch) && nvs() == corrupt &&
        !invalid.needsLegacyConsent(),
        "corrupt authority never falls back to legacy conversion or fresh setup");
}

// Separate OS processes reload only the durable TKPS image and SD tree. No Pet,
// scheduler, UI globals, or persistence object survives these cold boots.
static int coldProcess(const char *mode) {
  SimSd::root = "sd";
  fs::create_directories(SimSd::root);
  sdReady = true;
  nowMs = 10000;
  rtcSetEpoch(ANCHOR);
  if (!strcmp(mode, "--cold-egg-produce") || !strcmp(mode, "--cold-egg-boot")) {
    const fs::path asset = fs::path(SimSd::root) / "mons" / "keep.bin";
    const bool produce = !strcmp(mode, "--cold-egg-produce");
    if (produce) {
      fs::create_directories(asset.parent_path());
      std::ofstream(asset, std::ios::binary) << "sprite sentinel";
    } else {
      std::ifstream input("cold.tkps", std::ios::binary);
      std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
      need(saveImport(bytes.data(), bytes.size()));
    }
    const auto before = nvs();
    setup();
    need(gameplayPersistence.canMutate() && pet.awaitingStarter() && !gameplayPersistence.needsLegacyConsent());
    const auto state = committed();
    std::ifstream sprite(asset, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(sprite), {}};
    check(contents == "sprite sentinel" && party.count() == 0 && !state.pokemon &&
          (produce || nvs() == before),
          "separate-process fresh/starter cold boot retains egg, empty Party and SD sprite without conversion");
    std::vector<uint8_t> bytes(saveExportSize());
    need(saveExport(bytes.data(), bytes.size()) == bytes.size());
    std::ofstream output("cold.tkps", std::ios::binary);
    output.write((const char *)bytes.data(), bytes.size());
    need(output.good());
    return failures != 0;
  }
  if (!strcmp(mode, "--legacy-touch")) {
    legacy();
    const auto before = nvs();
    setup();
    need(!gameplayPersistence.ready() && gameplayPersistence.needsLegacyConsent() && nvs() == before);
    command = "HYBRID START MATCHED";
    loop();
    need(!gameplayPersistence.ready() && nvs() == before);
    g_touchX = 100; g_touchY = 285; g_touchDown = true; gTouchIrq = true;
    nowMs += 30; loop();
    nowMs += 1000; loop();
    need(!gameplayPersistence.ready() && nvs() == before);
    nowMs += 1100; loop();
    check(gameplayPersistence.canMutate() && pet.liveCollectionId == LIVE_ID,
          "on-device two-second hold converts once; old serial activation cannot bypass consent");
    return failures != 0;
  }
  if (!strncmp(mode, "--cold-produce", 14)) {
    if (!strcmp(mode, "--cold-produce-matched") || !strcmp(mode, "--cold-produce-box"))
      need(gameplayPersistence.begin(pet, MATCHED, rtcReadVerifiedEpoch));
    setup();
#if TAMAPOKE_PERSONAL_TEST
    if (gameplayPersistence.needsPersonalConsent()) {
      g_touchX = 100; g_touchY = 285; g_touchDown = true; gTouchIrq = true;
      nowMs += 30; loop(); nowMs += 1000; loop();
      need(!gameplayPersistence.ready());
      nowMs += 1100; loop();
      g_touchDown = false; gTouchIrq = true;
    }
#endif
    need(gameplayPersistence.canMutate() && pet.awaitingStarter());
    pet.chooseStarter(1);
    pet.eggTap(); pet.eggTap(); pet.eggTap();
    pet.feedCandy(); pet.clean(); pet.caress();
    startWildBattle(10, 1);
    btlFoe.hp = 1;
    onTap(130, 292); onTap(130, 292);
    need(btlOver && btlExpGain);
    onTap(233, 240);
    captureFromBattle(25);
    need(btlCaptured);
    const auto id = btlCaptureId;
    onTap(233, 240);
    need(gameplayPersistence.editStorage(OwnershipOperation::Deposit, 0).committed());
    need(gameplayPersistence.editStorage(OwnershipOperation::Withdraw, 0, id).committed());
    need(gameplayPersistence.activate(id, 0).committed());
    if (!strcmp(mode, "--cold-produce-box")) {
      need(gameplayPersistence.editStorage(OwnershipOperation::Deposit, 0).committed());
      need(logicalCollectionCount() == 1);
    }
    gameplayPersistence.recordSteps(250);
    gameplayPersistence.recordSteps(250);
    need(gameplayPersistence.buyItem(IT_POTION));
    need(gameplayPersistence.saveNow());
  } else {
    std::ifstream input("cold.tkps", std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
    need(saveImport(bytes.data(), bytes.size()));
    const auto before = nvs();
    const bool recover = !strcmp(mode, "--cold-recover");
    SaveState expected;
    if (!recover) expected = committed();
    setup();
    need(gameplayPersistence.canMutate() && !pet.isEgg());
    if (!strcmp(mode, "--cold-cut")) {
      pet.clean();
      pet.caress();
      operations = 0;
      cutAt = 1;
      afterPersistentOperation = cut;
      try { gameplayPersistence.saveNow(); need(false); } catch (const Outage &) {}
      afterPersistentOperation = nullptr;
      check(operations == 1, "cold fixture stops after the first durable checkpoint intent write");
    } else if (recover) {
      const auto recovered = committed();
      check(recovered.pokemon && recovered.pokemon->id == pet.liveCollectionId &&
            OwnershipTransactions::inspectStorage().committed(),
            "separate-process cold boot replays interrupted save without serial activation");
    } else {
      SaveState actual;
      need(BootStateHydration::capture(pet, actual, nowMs) && actual.pokemon);
      check(sameSnapshot(*actual.pokemon, *expected.pokemon) &&
            gameplayPersistence.playerEconomy() == expected.player.economy &&
            pet.badges == expected.player.badges[0] && nvs() == before &&
            OwnershipTransactions::inspectStorage().committed(),
            "separate-process cold boot automatically restores active care/moves/EXP, Party, SD and economy byte-exactly");
    }
  }
  std::vector<uint8_t> bytes(saveExportSize());
  need(saveExport(bytes.data(), bytes.size()) == bytes.size());
  std::ofstream output("cold.tkps", std::ios::binary);
  output.write((const char *)bytes.data(), bytes.size());
  need(output.good());
  return failures != 0;
}

static void bootAfterReset(Game &game, bool firstBoot) {
#if TAMAPOKE_PERSONAL_TEST
  if (firstBoot) {
    need(!game.storage.beginNormal(game.pet, rtcReadVerifiedEpoch));
    need(game.storage.needsPersonalConsent() && !game.storage.canMutate() && nvs().empty());
    need(game.storage.beginNormal(game.pet, rtcReadVerifiedEpoch, true));
    return;
  }
#endif
  need(game.storage.beginNormal(game.pet, rtcReadVerifiedEpoch));
}

static void stabilizationRecovery() {
  // Never use a real SD path: every operation below targets Fixture's temp tree.
  {
    Fixture fixture;
    legacy();
    need(collection.begin() == COLLECTION_OK);
    fs::create_directory(fixture.card / "mons");
    std::ofstream(fixture.card / "mons" / "keep.bin") << "asset";
    fs::create_directory(fixture.card / "unrelated");
    std::ofstream(fixture.card / "unrelated" / "keep.txt") << "config";
    fs::create_directories(fixture.card / "collection" / "migration");
    std::ofstream(fixture.card / "collection" / "migration" / "handoff.done") << "old";
    std::ofstream(fixture.card / "collection" / "bad.pkm") << "corrupt";
    nvs()["unknown_old_key"] = {1,2,3};
    nvsFor("hardware")["calibration"] = {9,8,7};
    const auto before = nvs();
    check(!gameReset() && nvs() == before, "no reset without durable physical authorization");
    audioRestoreSettings(false, 4); gLang = LANG_FR;
    const auto clock = rtcReadVerifiedEpoch();
    SimSd::failOpen = "/collection/.reset-probe";
    check(!gameReset(true) && gameResetPending() == 1 && nvs() == before,
          "unwritable SD reports incomplete reset and retains NVS with retry marker");
    SimSd::failOpen = nullptr;
    sdReady = false;
    check(!gameReset() && nvs() == before, "missing SD cannot falsely finish a pending reset");
    sdReady = true;
    check(gameReset() && gameResetPending() == 0 && nvs().empty() &&
          fs::is_empty(fixture.card / "collection") &&
          fs::exists(fixture.card / "mons" / "keep.bin") &&
          fs::exists(fixture.card / "unrelated" / "keep.txt") && rtcReadVerifiedEpoch() == clock &&
          nvsFor("hardware").at("calibration") == std::vector<uint8_t>({9,8,7}),
          "fresh start clears SD records, migrations and entire game NVS while preserving assets and RTC");
    audioRestoreSettings(true, 10); gLang = LANG_EN;
    check(deviceSettingsLoad() && !audioEnabled() && audioVolume() == 4 && gLang == LANG_FR,
          "device settings survive fresh start");
    for (int boot = 0; boot < 5; ++boot) {
      Game game;
      bootAfterReset(game, boot == 0);
      check(game.pet.awaitingStarter(), "fresh/reset game cold boots into normal starter flow");
    }
  }
  {
    Fixture fixture;
    legacy(); need(collection.begin() == COLLECTION_OK);
    nvsFor(DEVICE_NAMESPACE)["reset"] = {0xff};
    const auto before = nvs();
    check(gameResetPending() == -1 && !gameReset() && nvs() == before,
          "corrupt reset marker never authorizes automatic deletion");
    nvsFor(DEVICE_NAMESPACE).clear();
    nvsFaults().failReads.insert("reset");
    check(gameResetPending() == -1 && !gameReset() && nvs() == before,
          "reset-marker read failure never means blank or authorized game");
    nvsFaults().reset();
    nvsFor(DEVICE_NAMESPACE)["reset"] = {1};
    nvsFaults().wrongBlobType.insert("reset");
    check(gameResetPending() == -1 && !gameReset() && nvs() == before,
          "wrong-type marker is not mistaken for an absent marker");
    nvsFaults().reset(); nvsFor(DEVICE_NAMESPACE).clear();
    nvsFaults().failWrites.insert("erase_all");
    check(!gameReset(true) && gameResetPending() == 1 && nvs() == before,
          "NVS erase failure reports incomplete reset and retains replay marker");
    nvsFaults().reset();
    check(gameReset() && nvs().empty(), "retry finishes reset after NVS erase failure");
  }
  // Discover and cut every persistent reset operation, then resume on reboot.
  unsigned total = 0;
  for (unsigned stop = 0;; ++stop) {
    Fixture fixture;
    legacy(); need(collection.begin() == COLLECTION_OK);
    fs::create_directories(fixture.card / "collection" / "migration");
    std::ofstream(fixture.card / "collection" / "migration" / "box00.bin") << "old";
    std::ofstream(fixture.card / "collection" / "old.pkm") << "record";
    operations = 0; cutAt = stop;
    afterPersistentOperation = cut;
    try { need(gameReset(true)); } catch (const Outage &) {}
    afterPersistentOperation = nullptr;
    if (!stop) total = operations;
    if (gameResetPending() == 1) need(gameReset());
    if (!stop || stop >= 3) {
      // Before the reset intent is durable, the original game must remain.
      // Once cleanup starts, retry must converge to a blank game.
      if (nvs().empty()) {
        check(gameResetPending() == 0 && fs::is_empty(fixture.card / "collection"),
              "reset interruption replay converges to fully empty SD/NVS");
        Game game; bootAfterReset(game, true);
      } else check(nvs().count("init"), "pre-intent power cut preserves original game");
    }
    if (stop && stop >= total) break;
  }
}

static void stabilizationSettings() {
  Fixture fixture;
  legacy(); bindSketchToFixture();
  extern bool clockOpen;
  extern int clockH, clockM;
  void openClock();
  const auto age = pet.ageMinutes;
  const auto id = pet.liveCollectionId;
  openClock();
  const int minute = clockM;
  onTap(347, 215);
  check(clockOpen && clockM == (minute + 1) % 60, "Time minute + uses real visible touch handler");
  onTap(70, 309); onTap(290, 309);
  const auto sound = audioEnabled(); const auto volume = audioVolume();
  onTap(233, 364);
  check(!clockOpen && committed().lifecycle.seenEpoch == rtcReadVerifiedEpoch() &&
        pet.ageMinutes == age && pet.liveCollectionId == id,
        "Time OK commits adjusted RTC anchor without aging or replacing Pokemon");
  const auto expected = pet.lastSeenEpoch;
  bindSketchToFixture();
  check(pet.lastSeenEpoch == expected && audioEnabled() == sound && audioVolume() == volume,
        "time and sound restore after simulated reboot");
  openClock(); clockH = (clockH + 23) % 24;
  onTap(233, 364);
  check(!clockOpen && pet.lastSeenEpoch < expected && pet.ageMinutes == age,
        "manual backward clock changes rebase without free offline progression");
  openClock();
  nvsFaults().failWrites.insert("prefs");
  onTap(233, 364);
  check(clockOpen, "failed preference write keeps Time OK open for retry");
  nvsFaults().failWrites.clear();
  onTap(233, 364); check(!clockOpen, "Time OK succeeds after storage retry");
}

static int recoveryTouch(const char *mode) {
  Fixture fixture;
  legacy();
  if (!strcmp(mode, "--mismatch-fresh-touch")) nvs()["pmeta"] = {0xff};
  setup();
  need(!gameplayPersistence.canMutate());
  const auto original = nvs();
  g_touchX = 233; g_touchY = 365; g_touchDown = true; gTouchIrq = true;
  nowMs += 30; loop();
  for (int i = 0; i < 5; ++i) { nowMs += 5000; loop(); }
  g_touchDown = false; nowMs += 30; loop();
  check(nvs() == original && gameResetPending() == 0 && !gameplayPersistence.canMutate(),
        "persistent recovery and former reset control preserve all game data");
  return failures != 0;
}

static void automaticRecovery() {
  Fixture fixture;
  legacy();
  bindSketchToFixture();
  const auto base = nvs();
  const auto id = pet.liveCollectionId;
  gameplayPersistence.~GameplayPersistence(); new (&gameplayPersistence) GameplayPersistence;
  const auto card = std::exchange(SimSd::root, "");
  setup();
  need(!gameplayPersistence.canMutate());
  for (int i=0;i<4;++i) {
    nowMs += 5001; loop();
    check(!gameplayPersistence.canMutate() && nvs() == base,
          "automatic retry with missing SD preserves existing NVS");
  }
  SimSd::root = card;
  for (int i=0;i<3 && !gameplayPersistence.canMutate();++i) { nowMs += 5001; loop(); }
  check(gameplayPersistence.canMutate() && pet.liveCollectionId == id,
        "automatic recovery after SD reinsertion restores the same Pokemon");

  const auto paired = nvs();
  gameplayPersistence.~GameplayPersistence(); new (&gameplayPersistence) GameplayPersistence;
  nvsFaults().failReads.insert(SAVE_AUTHORITY_KEY_A);
  nvsFaults().failReads.insert(SAVE_AUTHORITY_KEY_B);
  setup();
  need(!gameplayPersistence.canMutate());
  nowMs += 30; loop();
  check(nvs()==paired && !gameplayPersistence.canMutate(),
        "failed checkpoint verification enters recovery without writing");
  nvsFaults().failReads.clear();
  nowMs+=501; loop();
  check(gameplayPersistence.canMutate() && pet.liveCollectionId==id,
        "next scheduled retry automatically accepts a readable verified checkpoint");
}

static void navigationRegression() {
  Fixture fixture;
  legacy();
  bindSketchToFixture();
  partyOpen = boxOpen = collectionOpen = gymOpen = gymPick = lanOpen = menuOpen = false;
  battleOpen = false;
  partyDetail = 0;
  gameplayPersistence.recordSteps(240);
  need(gameplayPersistence.saveNow());
  const auto before = nvs();
  const auto settingsBefore = nvsFor(DEVICE_NAMESPACE);
  const auto economy = gameplayPersistence.playerEconomy();
  bool cleanMenu = true;
  for (int i = 0; i < 4; ++i) {
    char label[64]; menuRowLabel(i, label, sizeof(label));
    cleanMenu &= !strstr(label, "FARM") && !strstr(label, "PARTY") && !strstr(label, "MART") && !strstr(label, "EXPLORE") && !strstr(label, "GYM");
  }
  check(cleanMenu, "main menu has no Farm, Party/Box, Mart or Explore rows");
  auto screen = [](const char *name) { return !strcmp(SCREEN_NAME[uiCurrentScreen()], name); };
  auto drag = [](int from, int to) {
    nowMs += 30; g_touchX = from; g_touchY = 174; g_touchDown = true; gTouchIrq = true; handleTouch();
    nowMs += 30; g_touchX = to; gTouchIrq = true; handleTouch();
    nowMs += 30; g_touchDown = false; gTouchIrq = true; handleTouch();
  };
  drag(340,130); need(partyOpen && !gymOpen);
  drag(340,130); need(screen("farm"));
  drag(340,130); need(screen("farm"));
  onTap(113,161); drag(130,340); need(screen("farm"));
  drag(130,340); need(partyOpen && !screen("farm"));
  onTap(233,340); render(); need(collectionOpen);
  drag(340,130); need(screen("farm"));
  drag(130,340); need(collectionOpen && boxOpen);
  drag(130,340); need(partyOpen && !boxOpen);
  drag(130,340); need(screen("main"));
  drag(130,340); need(gymOpen && gymPick);
  extern uint8_t rpickPage;
  onSwipeV(-1); need(rpickPage==1);
  drag(130,340); need(screen("mart"));
  drag(130,340); need(screen("mart"));
  onTap(233,174); drag(340,130);
  need(screen("mart") && gameplayPersistence.playerEconomy()==economy);
  drag(340,130); need(gymOpen && gymPick && rpickPage==1);
  drag(130,340); onTap(233,410); need(gymOpen && gymPick);
  onSwipeV(1); need(!rpickPage);
  drag(340,130); need(screen("main"));
  drag(130,340);
  check(gymOpen && gymPick,"real swipes Farm / Party and Box / Home / Battles / Mart, modal cancel and region paging");
  for (bool chooser : {true, false}) {
    gymOpen = true; gymPick = chooser;
    const int top = chooser ? 336 : 376;
    for (bool explore : {false, true}) {
      int x, w, h; uiGymActionRect(explore, top, &x, &w, &h);
      bool inside = w >= 44 && h >= 44;
      for (int xx : {x, x+w-1}) for (int yy : {top, top+h-1})
        inside &= (xx-233)*(xx-233)+(yy-233)*(yy-233) <= 231*231;
      check(inside, "Battle action rectangle is finger-sized and inside round bezel");
    }
    onTap(233, top+20);
    check(gymOpen && !lanOpen, "gap between Battle actions does not launch LAN");
    gymOpen = true; gymPick = chooser;
    onTap(301, top+22);
    check(screen("explore") && !lanOpen, "Explore action opens existing gameplay independently of LAN");
    onTap(233, 411);
    check(gymOpen && gymPick == chooser && !screen("explore"), "Explore Back restores its Gym screen");
    onTap(165, top+22);
    check(lanOpen && !gymOpen, "LAN action retains existing destination");
    onTap(233, 411);
    check(!lanOpen, "LAN Back remains functional");
  }
  check(nvs() == before && nvsFor(DEVICE_NAMESPACE) == settingsBefore,
        "navigation leaves game saves and independent settings byte-for-byte unchanged");
}

static void powerRegression() {
  Fixture fixture; legacy(); bindSketchToFixture();
  extern bool screenOff, wasPressed, touchWakePending, sackOpen, emuPowerKey, emuPowerLong;
  extern PowerSample emuPowerSample;
  extern BatteryPolicy batteryPolicy;
  extern uint32_t lastInteract, batteryNoticeUntil;
  extern uint8_t dimStage, powerBrightness;
  extern unsigned emuPowerBoots;
  extern unsigned emuPowerOffEvents, emuPowerWakeEvents;
  extern Arduino_Canvas *gfx;
  void render(); void handleSerial();
  partyOpen = boxOpen = collectionOpen = gymOpen = lanOpen = menuOpen = battleOpen = sackOpen = false;
  screenOff = wasPressed = touchWakePending = false;
  gTouchIrq = g_touchDown = false;
  dimStage = 0; lastInteract = nowMs; batteryNoticeUntil = 0;
  batteryPolicy = BatteryPolicy();
  emuTouchReadHook = []() { nowMs += 2; }; // I2C reads cross real millisecond boundaries
  const auto boots = emuPowerBoots;
  emuPowerKey = true; nowMs += 30; loop();
  check(screenOff && powerBrightness == 0, "physical short key blanks display in running gameplay");
  gfx->frameReady = false; render();
  check(!gfx->frameReady, "display off emits no AMOLED frame");
  gameplayPersistence.recordSteps(20);
  nowMs += 5 * PET_TICK_MS + 100; loop();
  check(!gameplayPersistence.pending(), "pending gameplay save commits on existing batched schedule while display is off");
  const auto age = pet.ageMinutes;
  nowMs += 61000; loop();
  check(pet.ageMinutes >= age && screenOff, "time progression continues while display is off");
  const auto saved = nvs();
  gameplayPersistence.recordSteps(240); need(gameplayPersistence.saveNow());
  const auto wakeEconomy = gameplayPersistence.playerEconomy();
  extern uint32_t confirmUntil;
  const auto confirmation = confirmUntil;
  g_touchX = 233; g_touchY = 180; g_touchDown = gTouchIrq = true;
  nowMs += 30; loop(); nowMs += 3300; loop();
  g_touchDown = false; nowMs += 30; loop();
  check(!touchWakePending && !wasPressed && !gTouchIrq,
        "wake release without a CST9217 interrupt clears gesture tracking");
  check(!screenOff && !partyOpen && !menuOpen && gameplayPersistence.playerEconomy() == wakeEconomy && confirmUntil == confirmation && emuPowerBoots == boots,
        "touch wake and held wake gesture cause no gameplay action, economy change or full boot");
  auto point = [](int x, int y, bool down, bool irq = false, uint32_t elapsed = 30) {
    g_touchX = x; g_touchY = y; g_touchDown = down; gTouchIrq = irq;
    nowMs += elapsed; loop();
  };
  auto tap = [&](int x, int y) { point(x,y,true,true); point(x,y,false); };
  auto drag = [&](int x, int y, int xx, int yy) {
    point(x,y,true,true); point(xx,yy,true); point(xx,yy,false);
  };
  auto screen = [](const char *name) { return !strcmp(SCREEN_NAME[uiCurrentScreen()], name); };
  // Every release below deliberately has NO interrupt, including ordinary input.
  for (int i = 0; i < 3; ++i) {
    tap(233,43); check(menuOpen, "ordinary menu tap after wake reaches onTap");
    tap(20,233); check(!menuOpen, "subsequent outside tap dismisses menu");
  }
  drag(340,174,130,174);
  check(partyOpen, "horizontal swipe after wake opens Party");
  tap(233,340);
  check(boxOpen, "Party Box control responds after wake");
  tap(170,58);
  check(partyOpen && !boxOpen, "Box Party tab responds after wake");
  drag(340,174,130,174);
  need(screen("farm"));
  drag(130,174,340,174); need(partyOpen);
  drag(130,174,340,174); need(screen("main"));
  drag(130,174,340,174); need(gymOpen && gymPick);
  drag(130,174,340,174);
  check(screen("mart"), "wake permits Farm and Mart paths through their own hubs");
  tap(233,174); // Ask to buy, then cancel with a separate swipe.
  drag(130,174,340,174);
  check(screen("mart") && gameplayPersistence.playerEconomy() == wakeEconomy,
        "Mart purchase controls and cancel respond without spending");
  tap(233,410);
  check(gymOpen && gymPick, "Mart Back touch returns to Battles");
  tap(233,395);
  check(screen("main"), "Battles close touch returns Home");
  drag(233,320,233,150);
  check(screen("card"), "vertical swipe after wake opens creature card");
  drag(233,320,233,150);
  check(screen("main"), "next vertical swipe closes creature card");
  pet.sleeping = false; confirmUntil = 0;
  point(233,180,true,true); point(233,180,true,false,3100);
  check(confirmUntil > nowMs, "ordinary long hold still opens its confirmation after wake");
  point(233,180,false); confirmUntil = 0;
  check(!screenOff && !touchWakePending && emuPowerBoots == boots,
        "ordinary touches and swipes never generate power events or reboot");

  // Player sleep is independent of display wake, including delayed I2C reads.
  pet.sleeping = true; pet.sleepAuto = SLEEP_PLAYER;
  int lightX, lightY; int uiSleepButton(int *, int *);
  uiSleepButton(&lightX, &lightY);
  extern uint32_t feedMenuUntil;
  extern bool trainOpen;
  feedMenuUntil = 0; trainOpen = false;
  tap(130,405); // Food
  check(pet.sleeping && !feedMenuUntil && !trainOpen, "sleeping care input is disabled");
  tap(233,43); check(menuOpen, "sleeping pet can still open navigation"); tap(20,233);
  lastInteract = nowMs - 90001; nowMs += 30; loop();
  point(lightX,lightY,true,true); point(lightX,lightY,true,false,1600);
  check(!screenOff && dimStage == 0 && pet.sleeping, "dimmed sleeping pet held wake restores display only");
  point(lightX,lightY,false);
  emuPowerKey = true; nowMs += 30; loop();
  tap(lightX,lightY);
  check(!screenOff && pet.sleeping, "blanked display wake preserves player sleep and consumes Light tap");
  tap(lightX,lightY);
  check(!pet.sleeping && !screenOff, "next independent Light tap wakes player-slept pet");
  for (int i=0; i<4; ++i) {
    emuPowerKey = true; nowMs += 30; loop();
    check(screenOff, "repeated PWR short press blanks once");
    emuPowerKey = true; nowMs += 30; loop();
    tap(233,43); check(!screenOff && menuOpen, "repeated PWR wake permits ordinary tap"); tap(20,233);
  }

  // A dimmed-but-lit screen must consume just one gesture and reset dimStage
  // immediately, so a rapid second tap cannot be mistaken for another wake.
  lastInteract = nowMs - 90001; nowMs += 30; loop();
  check(dimStage == 1 && !screenOff, "inactivity dims before wake test");
  tap(233,43);
  check(!menuOpen && !touchWakePending && dimStage == 0, "dim wake consumes exactly one tap");
  tap(233,43); check(menuOpen, "first separate tap after dim wake works");
  tap(20,233);

  emuPowerKey = true; nowMs += 30; loop();
  emuPowerKey = true; nowMs += 30; loop();
  check(!screenOff && !touchWakePending, "power key off and wake do not fabricate a touch gesture");
  tap(233,43); check(menuOpen, "first tap after power-key wake works"); tap(20,233);
  lastInteract = nowMs - 90001; nowMs += 30; loop();
  drag(340,174,130,174);
  check(!screenOff && dimStage == 0 && !partyOpen, "dim wake swipe restores brightness without navigation");
  drag(340,174,130,174);
  check(partyOpen, "independent swipe after dim wake navigates normally");
  tap(233,395);
  // Key-off and touch IRQ in one pass must not produce off-then-on toggles.
  const auto offEvents = emuPowerOffEvents, wakeEvents = emuPowerWakeEvents;
  emuPowerKey = true; point(233,43,true,true);
  check(screenOff && touchWakePending && emuPowerOffEvents == offEvents + 1 && emuPowerWakeEvents == wakeEvents,
        "simultaneous key-off and touch stay off with exactly one display event");
  point(233,43,true); point(233,43,false);
  check(screenOff && !touchWakePending, "held/released canceled touch cannot undo key-off");
  tap(233,43);
  check(!screenOff && !menuOpen && !touchWakePending && emuPowerWakeEvents == wakeEvents + 1,
        "next touch wakes without duplicate toggle");
  // Power-key wake concurrent with a touch consumes that gesture only.
  emuPowerKey = true; nowMs += 30; loop();
  emuPowerKey = true; point(233,43,true,true); point(233,43,false);
  check(!screenOff && !menuOpen && !touchWakePending && emuPowerOffEvents == offEvents + 2 &&
        emuPowerWakeEvents == wakeEvents + 2, "concurrent key and touch wake occur exactly once");
  tap(233,43); check(menuOpen, "next tap after concurrent wake works"); tap(20,233);
  const auto reads = emuTouchReads;
  for (int i = 0; i < 4; ++i) point(233,43,false);
  check(emuTouchReads == reads, "idle controller is not polled after wake release");
  // Training's early touch path must also consume a wake gesture.
  extern uint16_t sackHits;
  extern uint32_t sackUntil;
  sackOpen = true; screenOff = true; sackHits = 0; sackUntil = nowMs + 10000;
  g_touchX = 233; g_touchY = 180;
  g_touchDown = gTouchIrq = true; nowMs += 30; loop();
  g_touchDown = false; nowMs += 30; loop();
  check(!screenOff && !sackHits && gameplayPersistence.playerEconomy() == wakeEconomy,
        "training wake is swallowed before rapid-tap handler");
  tap(233,180); tap(233,180);
  check(sackHits == 2, "separate training taps immediately after wake both count");
  sackOpen = false;
  emuPowerSample = {true,1,3500,12,0,0};
  nowMs += 5000; loop(); nowMs += 5000; loop(); nowMs += 5000; loop();
  check(batteryPolicy.level == BatteryLevel::Low && batteryPolicy.saveAttempted,
        "three reliable low samples warn and commit one safety save");
  const auto generation = gameplayPersistence.generation();
  nowMs += 5000; loop(); nowMs += 5000; loop();
  check(gameplayPersistence.generation() == generation, "continued low samples do not repeatedly save");
  emuPowerSample.millivolts = 3300; emuPowerSample.percent = 3;
  nowMs += 5000; loop(); nowMs += 5000; loop(); nowMs += 5000; loop();
  check(batteryPolicy.level == BatteryLevel::Critical && powerBrightness <= 35,
        "confirmed critical battery caps display load");
  nowMs += 16000; loop();
  check(screenOff && powerBrightness == 0, "critical battery enters protective display idle after warning");
  tap(233,43);
  check(!screenOff && !touchWakePending, "critical battery touch wake clears stale inactivity and release");
  point(233,43,false,false,14000);
  check(!screenOff, "critical battery grants a fresh inactivity interval after wake");
  tap(233,43); check(menuOpen && !screenOff, "ordinary input remains usable during critical warning");
  tap(20,233);
  point(10,10,true,true); point(10,10,true,false,16000);
  check(!screenOff, "held touch is activity for critical battery idle");
  point(10,10,false); point(10,10,false,false,15001);
  check(screenOff, "critical battery protection resumes after actual release and inactivity");
  emuPowerSample = {true,1,4000,87,1,0}; nowMs += 5000; loop();
  emuPowerKey = true; nowMs += 30; loop();
  check(!screenOff && batteryPolicy.level == BatteryLevel::Normal, "USB recovery and key wake resume without reboot");
  lastInteract = nowMs; nowMs += 300001; loop();
  check(screenOff && powerBrightness == 0, "five minute inactivity fully blanks AMOLED");
  // Recovery must keep power input available during a persistent missing SD.
  gameplayPersistence.~GameplayPersistence(); new (&gameplayPersistence) GameplayPersistence;
  const auto recoveryCard = std::exchange(SimSd::root, "");
  const auto blockedSave = nvs();
  emuPowerKey = true; nowMs += 30; loop();
  check(!screenOff && !gameplayPersistence.canMutate() && nvs() == blockedSave,
        "power key wakes even when gameplay authority is blocked");
  emuPowerKey = true; nowMs += 30; loop();
  g_touchX = 233; g_touchY = 365; g_touchDown = gTouchIrq = true;
  nowMs += 30; loop(); nowMs += 4000; loop();
  g_touchDown = false; nowMs += 30; loop();
  check(!screenOff && !touchWakePending && nvs() == blockedSave && !gameResetPending(),
        "recovery wake hold cannot trigger Fresh Start or its confirmation");
  point(10,10,true,true);
  emuPowerKey = true; point(10,10,true);
  point(10,10,true); point(10,10,false);
  check(screenOff && !touchWakePending && !wasPressed && nvs() == blockedSave,
        "key-off during held recovery touch stays off through release without IRQ");
  tap(10,10);
  check(!screenOff && !touchWakePending && !wasPressed && nvs() == blockedSave,
        "next recovery touch wakes once and releases without changing saves");
  command = "POWER STATUS"; handleSerial();
  check(command == nullptr && nvs() == blockedSave, "POWER STATUS remains available read-only during recovery");
  SimSd::root = recoveryCard;
  sdReady = true;
  bindSketchToFixture();
  batteryNoticeUntil = 0; lastInteract = nowMs;
  setup();
  emuTouchReadHook = nullptr;
  check(emuPowerBoots == boots + 1, "actual setup increments boot evidence; ordinary wake does not");
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc==2 && !strcmp(argv[1], "--export-farm-fixture")) return exportFarmPair();
  if (argc == 4 && (!strcmp(argv[1], "--inspect-pmeta") || !strcmp(argv[1], "--validate-pair"))) {
    // Only the in-memory NVS emulator receives the export. Never replay,
    // beginNormal, Party::begin, SD initialization, or write to the supplied tree.
    std::ifstream input(argv[2], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
    if (!saveImport(bytes.data(), bytes.size())) return 2;
    SimSd::root = argv[3];
    sdReady = fs::is_directory(SimSd::root);
    nvsFaults().reset();
    SimSd::writeAttempts = 0;
    const auto before = nvs();
    const auto sd = collection.inspectBootStorage();
    Party::reportSavedRoster();
    SaveState state;
    const auto authority = SaveAuthority{}.inspect({inspectSavedOwnership}, state, SaveAuthority::Inspection::Boot);
    const auto ownership = OwnershipTransactions::inspectStorage();
    printf("OFFLINE READ ONLY: SD=%u authority-status=%u key=%s ownership-status=%u ownership-key=%s\n",
      (unsigned)sd, (unsigned)authority.status, authority.key ? authority.key : "-",
      (unsigned)ownership.status, ownership.key ? ownership.key : "-");
    const bool unchanged = nvs() == before && !nvsFaults().writeAttempts &&
      !nvsFaults().blobWriteAttempts && !nvsFaults().writeOpens && !SimSd::writeAttempts;
    printf("OFFLINE READ ONLY: zero-write-verification=%s\n", unchanged ? "PASS" : "FAIL");
    if (!unchanged) return 3;
    if (!strcmp(argv[1], "--validate-pair")) {
      const bool ready = sd == COLLECTION_OK && authority.status == SaveAuthorityStatus::Committed &&
                         ownership.committed();
      printf("OFFLINE PAIR ADMISSION=%s mode=%s\n", ready ? "PASS" : "FAIL",
             TAMAPOKE_PERSONAL_TEST ? "Personal" : "Hybrid");
      return ready ? 0 : 4;
    }
    return 0;
  }
  if (argc == 2 && (!strcmp(argv[1], "--legacy-fresh-touch") || !strcmp(argv[1], "--mismatch-fresh-touch")))
    return recoveryTouch(argv[1]);
  if (argc == 2) return coldProcess(argv[1]);
  personalIsolation();
  pmetaBlockDiagnostics();
  normalBootAdmission();
  freshAndEgg();
  mutationsAndBackup();
  faultsAndPowerLoss();
  offline();
  sketchGameplay();
  captureFailures();
  capturePowerCuts();
  gymPowerCuts();
  endingsAndActivation();
  focusSwitching();
  lifecyclePowerCuts();
  activationAndReleasePowerCuts();
  farmGameplay();
  farmInterruptions();
  farmDamageAndLimits();
  farmStorageAndBalance();
  farmClocks();
  martAndBag();
  battleEconomyRegression();
  economyPowerCuts();
  exploreGameplay();
  boxGameplay();
  economyAndLegacyLimits();
  retainedBoxUpgrades();
  actualCoworkerUpgrades();
  stabilizationRecovery();
  stabilizationSettings();
  navigationRegression();
  farmTouch();
  powerRegression();
  automaticRecovery();
  return failures != 0;
}
