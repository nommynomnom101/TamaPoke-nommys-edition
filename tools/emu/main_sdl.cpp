// TamaPoke desktop emulator: runs the real sketch, draws the real framebuffer,
// and feeds mouse clicks in as touch events. Serial commands come from stdin.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <conio.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#include <sys/select.h>
#endif
#include <SDL.h>   // sdl2-config puts the SDL2 dir on the include path
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "boot_authority.h"
void onSwipe(int dir);
#include <chrono>
#include <thread>
#include <string>
#include <deque>

#if TAMAPOKE_AUTHORITY_GAMEPLAY
#include "gameplay_save.h"
#include "rtcbat.h"
#include <filesystem>
#include <random>

struct GameplayFixture {
  std::filesystem::path card;
  bool create() {
    std::error_code error;
    const auto parent = std::filesystem::temp_directory_path(error);
    if (error) return false;
    std::random_device random;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
      const auto candidate = parent / ("tamapoke-fixture-" + std::to_string(random()));
      if (std::filesystem::create_directory(candidate, error)) {
        card = candidate;
        return true;
      }
    }
    return false;
  }
  ~GameplayFixture() {
    if (card.empty()) return;
    std::error_code error;
    std::filesystem::remove_all(card, error);
  }
};
#endif

#if TAMAPOKE_AUTHORITY_BOOT
void emuSetSdRoot(const char *path);
#endif

// --- Arduino runtime globals ---
uint32_t g_seed = 0xC0FFEE;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

// millis() lives in clock.cpp so the headless tests share it
void FakeESP::restart() { Serial.println("emu: ESP.restart() -> exiting"); exit(0); }

// --- stdin-backed serial ---
static std::deque<std::string> g_lines;
static std::string g_partial;
static void queueSerialChar(char c) {
  if (c == '\n') { g_lines.push_back(g_partial); g_partial.clear(); }
  else if (c == '\b') { if (!g_partial.empty()) g_partial.pop_back(); }
  else if (c != '\r') g_partial += c;
}

static void pumpStdin() {
#ifdef _WIN32
  DWORD mode;
  const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  if (GetConsoleMode(input, &mode)) {
    while (_kbhit()) {
      const int c = _getch();
      if (c == 0 || c == 224) { if (_kbhit()) _getch(); continue; }
      queueSerialChar(c == '\r' ? '\n' : static_cast<char>(c));
    }
  } else if (GetFileType(input) == FILE_TYPE_PIPE) {
    DWORD available;
    char bytes[512];
    if (PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) && available) {
      const int count = _read(0, bytes, available < sizeof(bytes) ? available : sizeof(bytes));
      for (int i = 0; i < count; ++i) queueSerialChar(bytes[i]);
    }
  }
#else
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(0, &fds);
  struct timeval tv = { 0, 0 };
  while (select(1, &fds, nullptr, nullptr, &tv) > 0) {
    char buf[512];
    ssize_t n = read(0, buf, sizeof(buf));
    if (n <= 0) break;
    for (ssize_t i = 0; i < n; i++) queueSerialChar(buf[i]);
    FD_ZERO(&fds); FD_SET(0, &fds); tv = { 0, 0 };
  }
#endif
}
// --- simulating a crash ---
//
// The board keeps its breadcrumb in RTC memory, which survives a panic but not
// a power cycle. A process has no such thing, so the emulator parks the crumb
// in a file beside the save and re-execs itself: the window closes and reopens
// reporting the crash, which is exactly what a player sees.
//
// PANIC is handled HERE and never reaches the firmware, because a serial
// command that fakes a crash has no business existing on real hardware.
static std::string g_crashFile;
void emuSetResetReason(int r);
extern uint32_t gCrumbMagic, gCrumbScreen, gCrumbHeap;
static char **g_argv = nullptr;

static void crashArmAndReexec(int reason) {
  FILE *f = fopen(g_crashFile.c_str(), "wb");
  if (f) {
    fprintf(f, "%d %u %u %u\n", reason, gCrumbMagic, gCrumbScreen, gCrumbHeap);
    fclose(f);
  }
  printf("\nemu: simulating a %s -- restarting the way the board would\n\n",
         reason == ESP_RST_PANIC ? "PANIC" : "TASK WATCHDOG");
  fflush(stdout);
#ifdef _WIN32
  _execv(g_argv[0], g_argv);
#else
  execv("/proc/self/exe", g_argv);      // linux
  execv(g_argv[0], g_argv);             // macos and anything else
#endif
  perror("emu: could not re-exec");
  exit(1);
}

// Reads back what the "crash" left behind, so the firmware's bootReport() sees
// exactly the state a real panic would have left in RTC memory.
static void crashRestore() {
  FILE *f = fopen(g_crashFile.c_str(), "rb");
  if (!f) return;
  unsigned magic = 0, screen = 0, heap = 0; int reason = 0;
  if (fscanf(f, "%d %u %u %u", &reason, &magic, &screen, &heap) == 4) {
    emuSetResetReason(reason);
    gCrumbMagic = magic; gCrumbScreen = screen; gCrumbHeap = heap;
  }
  fclose(f);
  remove(g_crashFile.c_str());
}

int FakeSerial::available() {
#if !TAMAPOKE_AUTHORITY_BOOT
  // intercept the emulator-only commands before the firmware ever sees them
  while (!g_lines.empty()) {
    const std::string &l = g_lines.front();
    if (l == "PANIC") { g_lines.pop_front(); crashArmAndReexec(ESP_RST_PANIC); }
    else if (l == "WDT") { g_lines.pop_front(); crashArmAndReexec(ESP_RST_TASK_WDT); }
    else break;
  }
#endif
  return g_lines.empty() ? 0 : 1;
}
String FakeSerial::readStringUntil(char) {
  if (g_lines.empty()) return String("");
  String s(g_lines.front());
  g_lines.pop_front();
  return s;
}

// --- NVS persistence ---
void nvsLoad(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return;
  uint32_t n = 0;
  if (fread(&n, 4, 1, f) != 1) { fclose(f); return; }
  for (uint32_t i = 0; i < n; i++) {
    uint32_t kl = 0, vl = 0;
    if (fread(&kl, 4, 1, f) != 1 || kl > 64) break;
    std::string k(kl, 0);
    if (fread(&k[0], 1, kl, f) != kl) break;
    if (fread(&vl, 4, 1, f) != 1 || vl > 4096) break;
    std::vector<uint8_t> v(vl);
    if (vl && fread(v.data(), 1, vl, f) != vl) break;
    nvs()[k] = v;
  }
  fclose(f);
}
void nvsSave(const char *path) {
  FILE *f = fopen(path, "wb");
  if (!f) return;
  uint32_t n = nvs().size();
  fwrite(&n, 4, 1, f);
  for (auto &kv : nvs()) {
    uint32_t kl = kv.first.size(), vl = kv.second.size();
    fwrite(&kl, 4, 1, f); fwrite(kv.first.data(), 1, kl, f);
    fwrite(&vl, 4, 1, f); if (vl) fwrite(kv.second.data(), 1, vl, f);
  }
  fclose(f);
}

// the sketch
void emuSetSpriteDir(const char *);
#include "dex.h"
void startBattle(int16_t dex, uint8_t lvl);
void startWildBattle(int16_t dex, uint8_t lvl);
void battleTap(int16_t x, int16_t y);
extern bool battleOpen;
extern Combatant btlYou, btlFoe;
extern uint32_t btlLungeUntil[2], btlHitUntil[2];
extern uint8_t btlMenu;
void startTrainerBattle(uint8_t idx, bool hard);
void onTap(int16_t x, int16_t y);   // the first-boot shots tap their way in
extern bool gymOpen, playerOpen;
extern uint16_t collectionPageCount;
extern bool collectionPageMore;
extern bool galleryDirty;
extern uint8_t galleryRegion;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
int wavMain(const char *path, const char *demo);
extern bool lanOpen;
extern uint8_t btlMyAct;
extern uint8_t btlTrainGain, btlTrainWhich;
extern bool lanWantHost;
extern bool gShowAllAvatars;
#define PICK_LAN 0xFF
uint8_t squadCap(uint8_t, bool);
#include "link.h"
extern Link lan;
void startLinkBattle();
extern uint8_t playerPage;
extern bool gymHard, pickOpen;
extern uint8_t partyDetail;
extern bool boxOpen; extern uint8_t boxSwapFrom;
extern bool btlNewBadge; extern uint32_t btlWinUntil;
extern uint8_t pickTrainer, pickPage;
void pickDefault(uint8_t cap);
extern bool pickHard;
void startSpeedGame();
void setup();
void loop();
#if TAMAPOKE_AUTHORITY_GAMEPLAY
void onTap(int16_t x, int16_t y);
#endif
void render();
extern Arduino_Canvas *gfx;
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick, trainOpen, movePickOpen;
extern uint8_t cardPage;

#define PANEL 466

// Headless capture, so the layout can be checked without a display. Writes a
// PPM (no image library needed); convert with `sips -s format png`.
static void writePPM(const char *path) {
  const uint16_t *fb = gfx->buffer();
  FILE *f = fopen(path, "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
  fprintf(f, "P6\n%d %d\n255\n", PANEL, PANEL);
  for (int i = 0; i < PANEL * PANEL; i++) {
    uint16_t c = fb[i];
    int x = i % PANEL, y = i / PANEL, dx = x - 233, dy = y - 233;
    uint8_t r = ((c >> 11) & 31) * 255 / 31;
    uint8_t g = ((c >> 5) & 63) * 255 / 63;
    uint8_t b = (c & 31) * 255 / 31;
    if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }  // off-panel
    fputc(r, f); fputc(g, f); fputc(b, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

static int shotMode(const char *screen, const char *out, int lvl, int iv, int dex) {
  setup();
  for (int i = 0; i < 4; i++) loop();          // let the sketch settle
  bool firstBoot = !strcmp(screen, "starter") || !strcmp(screen, "starterj") ||
                   !strcmp(screen, "region");
  if (pet.awaitingStarter() && !firstBoot) pet.chooseStarter(4);
  if (!strcmp(screen, "egg")) {
    // a few species registered, so the lottery is past the starter case and the
    // region pill has something to switch between
    for (int d = 1; d <= 40; d++) pet.dbgHatchAs(d, false);
    pet.newEgg();
  }
  // dbgHatchAs() clears starterPick, so hatching here would skip the very
  // screen the first-boot shots are trying to photograph.
  if (pet.isEgg() && !firstBoot && strcmp(screen, "egg")) pet.dbgHatchAs(dex, false);
  if (lvl > 0) pet.ageMinutes = (uint32_t)(lvl - 1) * MINUTES_PER_LEVEL;
  if (iv >= 0) {
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = iv;
    pet.trAtk = pet.trMaxAtk(); pet.trDef = pet.trMaxDef(); pet.trSpe = pet.trMaxSpe();
  }
  // The learn prompt is modal and would cover whatever screen was asked for.
  // It started firing for every shot once dex_moves.py gained the cheap early
  // attacks, because a creature now genuinely has moves waiting.
  while (pet.hasLearnOffer()) pet.declineLearn();
  // "region" is step one of the first boot and "starter" is step two, so the
  // second one gets there the way a player does: by tapping a region.
  if (!strcmp(screen, "starter")) onTap(233, 108 + 30);        // KANTO
  if (!strcmp(screen, "starterj")) onTap(233, 108 + 72 + 30);  // JOHTO
  for (int i = 0; i < 2; i++) loop();          // pick up the sprite for the new species
  cardOpen = galleryOpen = clockOpen = kbOpen = false;
  menuOpen = partyOpen = partyPick = trainOpen = movePickOpen = false;
  if (!strcmp(screen, "battle"))      { cardOpen = true; cardPage = 1; }
  else if (!strcmp(screen, "profile")){ cardOpen = true; cardPage = 0; }
  else if (!strcmp(screen, "medals")) { cardOpen = true; cardPage = 3; }
  else if (!strcmp(screen, "progress")){cardOpen = true; cardPage = 4; }
  else if (!strcmp(screen, "gallery")) {
    // The grid is static and guarded by galleryDirty, so setting galleryOpen
    // alone leaves the screenshot black -- the real UI sets both.
    galleryOpen = true;
    galleryDirty = true;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strcmp(screen, "gallery2")) {   // the second region
    galleryOpen = true;
    galleryDirty = true;
    galleryRegion = 1;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strcmp(screen, "clock"))   clockOpen = true;
  else if (!strcmp(screen, "menu"))    menuOpen = true;
  else if (!strcmp(screen, "train"))   trainOpen = true;
  else if (!strcmp(screen, "moves"))   { cardOpen = true; cardPage = 2; }
  else if (!strcmp(screen, "movepick")) { movePickOpen = true; }
  else if (!strcmp(screen, "battle2")) { startBattle(9, 50); }
  else if (!strcmp(screen, "btlmenu")) { startTrainerBattle(3, false); }
  else if (!strcmp(screen, "btlswitch")) { startTrainerBattle(3, false); btlMenu = 2; }
  else if (!strcmp(screen, "btlmoves")) { startTrainerBattle(3, false); btlMenu = 1; }
  else if (!strcmp(screen, "battleanim")) {
    startBattle(9, 50);
    btlFoe.hp = btlFoe.maxHp / 3;      // bar mid-drain
    btlLungeUntil[0] = millis() + 130; // you mid-lunge
    btlHitUntil[1] = millis() + 300;   // foe flinching
  }
  else if (!strcmp(screen, "gyms")) { gymOpen = true; }
  else if (!strcmp(screen, "gympick")) { gymOpen = true; gymPick = true; }
  else if (!strcmp(screen, "dexpick")) {
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
    galleryOpen = true; galleryPick = true;
  }
  else if (!strcmp(screen, "gymsj")) { gymOpen = true; gymRegion = 1; }
  else if (!strcmp(screen, "gymsh")) { gymOpen = true; gymRegion = 2; }
  else if (!strcmp(screen, "lan")) { lanOpen = true; lan.state = LINK_OFF; }
  else if (!strcmp(screen, "lanpick")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    lanWantHost = true;
    pickTrainer = PICK_LAN; pickHard = false; pickPage = 0;
    pickDefault(squadCap(PICK_LAN, false));
    pickOpen = true;
  }
  else if (!strcmp(screen, "lanlost")) { lanOpen = true; lan.begin(true,"D"); lan.state = LINK_LOST; }
  else if (!strcmp(screen, "lanready") || !strcmp(screen, "lanbattle") ||
           !strcmp(screen, "landone") || !strcmp(screen, "lanwait")) {
    // No radio here, so the pairing is faked at the point the radio would have
    // finished it: both squads present, state READY. Everything past this --
    // layout, the battle screen, the guest's restrictions -- is the real code.
    pet.renameTrainer("DYLAN");
    lan.begin(true, "DYLAN");
    snprintf(lan.peerName, sizeof(lan.peerName), "%s", "MISTY");
    static const int mineDex[] = {9, 25, 143}, theirDex[] = {6, 65, 131};
    for (int i = 0; i < 3; i++) {
      Pet t; t.dbgHatchAs(mineDex[i], false);
      t.ivAtk = t.ivDef = t.ivSpe = t.ivHp = 25;
      t.ageMinutes = 49UL * MINUTES_PER_LEVEL; t.relearnFromLevel();
      PartyMon m; m.dex = mineDex[i]; m.level = 50;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      for (int k = 0; k < MOVE_SLOTS; k++) m.moves[k] = t.moves[k];
      party.replaceAt(i, m);
      Combatant mc; combatantFromParty(mc, m);
      LinkMon mine; linkMonFrom(mine, mc); lan.addMon(mine);

      Pet u; u.dbgHatchAs(theirDex[i], false);
      u.ivAtk = u.ivDef = u.ivSpe = u.ivHp = 25;
      u.ageMinutes = 49UL * MINUTES_PER_LEVEL; u.relearnFromLevel();
      Combatant c; combatantFromPet(c, u);
      LinkMon lm; linkMonFrom(lm, c);
      lan.theirs[i] = lm;
    }
    lan.theirsN = 3;
    lan.state = LINK_READY;
    if (!strcmp(screen, "lanbattle")) { startLinkBattle(); }
    else if (!strcmp(screen, "landone")) { lan.state = LINK_DONE; lan.youWon = true; lanOpen = true; }
    else if (!strcmp(screen, "lanwait")) {
      startLinkBattle();
      btlMyAct = LINK_ACT_MOVE(0);      // tapped, rival has not chosen yet
    }
    else lanOpen = true;
  }
  else if (!strcmp(screen, "box")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    static const int b[]={6,65,68,143,12,131,94,25};
    for(int i=0;i<8;i++){ PartyMon m; m.dex=b[i]; m.level=30+i*4;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; m.shiny=(i==3);
      party.box[i]=m; }
    party.boxSave();
    partyOpen=true; boxOpen=true; boxSwapFrom=1;
  }
  else if (!strcmp(screen, "win")) {
    startTrainerBattle(2, true);
    btlNewBadge = true; btlWinUntil = 60000; pet.badgesHard = 0x07;
    btlTrainGain = 8; btlTrainWhich = 2;
  }
  else if (!strcmp(screen, "pmon")) {
    Pet t; t.dbgHatchAs(131,false); t.ivAtk=t.ivDef=t.ivSpe=t.ivHp=27;
    t.ageMinutes=53UL*MINUTES_PER_LEVEL; t.relearnFromLevel();
    PartyMon m; m.dex=131; m.level=54; m.shiny=1;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=27; m.trAtk=m.trDef=m.trSpe=40;
    for(int k=0;k<MOVE_SLOTS;k++) m.moves[k]=t.moves[k];
    snprintf(m.nick,sizeof(m.nick),"NESSIE");
    party.replaceAt(0,m);
    partyOpen = true; partyDetail = 1;
  }
  else if (!strcmp(screen, "pick")) {
    static const int fill[]={9,25,143,94,131,3};
    static const int fill6[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=fill6[i]; m.level=40+i*6;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    pickTrainer = 7; pickHard = false; pickPage = 0;
    pickDefault(6); pickOpen = true;
  }
  else if (!strcmp(screen, "gymshard")) { gymOpen = true; gymHard = true; pet.badgesHard = 0x03; }
  else if (!strcmp(screen, "speed")) { startSpeedGame(); }
  else if (!strcmp(screen, "avatars")) {
    pet.renameTrainer("DYLAN");
    playerOpen = true;
    gShowAllAvatars = true;
  }
  else if (!strcmp(screen, "player")) { pet.renameTrainer("DYLAN"); pet.badges = 0xBF; pet.badgesHard = 0x0A; pet.streak = 5; playerOpen = true; }
  else if (!strcmp(screen, "player2")) {
    pet.renameTrainer("DYLAN");
    pet.badgesX[0] = 0x3F; pet.badgesHardX[0] = 0x05;   // Johto
    playerOpen = true; playerPage = 1;
  }
  else if (!strcmp(screen, "medals2")) { pet.medals = 0x5B; pet.totalMedals = 12; playerOpen = true; playerPage = 1; }
  else if (!strcmp(screen, "gymfight")) { startTrainerBattle(0, false); }
  else if (!strcmp(screen, "learn")) {
    // fill the four slots, then cross a gate so the offer has to be answered
    pet.relearnFromLevel();
    pet.lastLearnLevel = 0;
    pet.checkLearnGates();
  }
  else if (!strcmp(screen, "party") || !strcmp(screen, "partyfull")) {
    partyOpen = true;
    static const int fill[] = { 6, 25, 149, 94, 143, 131 };
    static const char *nk[] = { "EMBER", "SPARK", "", "SPOOK", "", "" };
    int n = !strcmp(screen, "partyfull") ? 6 : 3;
    for (int i = 0; i < n; i++) {
      PartyMon m;
      m.dex = fill[i]; m.level = 40 + i * 7; m.shiny = (i == 2);
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      snprintf(m.nick, sizeof(m.nick), "%s", nk[i]);
      party.replaceAt(i, m);
    }
    if (!strcmp(screen, "partyfull")) partyPick = true;
  }
  render();
  writePPM(out);
  return 0;
}

#if TAMAPOKE_PERSONAL_TEST
// The isolated, automated fixtures must take the same physical consent path
// as a player. Interactive Personal sessions still require the user's hold.
static bool consentForSmoke() {
  if (!gameplayPersistence.needsPersonalConsent()) return gameplayPersistence.canMutate();
  g_touchX = 233; g_touchY = 290; g_touchDown = true; emuFireInterrupt();
  std::this_thread::sleep_for(std::chrono::milliseconds(30)); loop();
  std::this_thread::sleep_for(std::chrono::milliseconds(2100)); loop();
  g_touchDown = false; emuFireInterrupt();
  std::this_thread::sleep_for(std::chrono::milliseconds(30)); loop();
  return gameplayPersistence.canMutate();
}
#endif

int main(int argc, char **argv) {
  int scale = 2;
  unsigned frameLimit = 0;
  g_argv = argv;
  const char *save = "tamapoke.nvs";
  const char *shot = nullptr, *shotOut = "shot.ppm";
  const char *wav = nullptr, *demo = nullptr;
  int shotLvl = 0, shotIv = -1, shotDex = 6;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--fast") && i + 1 < argc) emuSetTimeScale(atoi(argv[++i]));
    else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frameLimit = atoi(argv[++i]);
#if TAMAPOKE_AUTHORITY_GAMEPLAY
    else if (!strcmp(argv[i], "--save") || !strcmp(argv[i], "--sd") || !strcmp(argv[i], "--wipe")) {
      fprintf(stderr, "Checkpoint gameplay uses a new in-memory save and temporary SD fixture\n");
      return 1;
    }
#else
    else if (!strcmp(argv[i], "--save") && i + 1 < argc) save = argv[++i];
#endif
    else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
    else if (!strcmp(argv[i], "--demo") && i + 1 < argc) demo = argv[++i];
    else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--out") && i + 1 < argc) shotOut = argv[++i];
    else if (!strcmp(argv[i], "--lvl") && i + 1 < argc) shotLvl = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--iv") && i + 1 < argc) shotIv = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--dex") && i + 1 < argc) shotDex = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--sprites") && i + 1 < argc) emuSetSpriteDir(argv[++i]);
#if TAMAPOKE_AUTHORITY_BOOT && !TAMAPOKE_AUTHORITY_GAMEPLAY
    else if (!strcmp(argv[i], "--sd") && i + 1 < argc) emuSetSdRoot(argv[++i]);
    else if (!strcmp(argv[i], "--wipe")) { fprintf(stderr, "Authority preview cannot wipe saves\n"); return 1; }
#elif !TAMAPOKE_AUTHORITY_BOOT
    else if (!strcmp(argv[i], "--wipe")) { remove(save); }
#endif
  }
  // Audio preview: no SDL, no board -- just a file you can listen to.
  if (wav) return wavMain(wav, demo);
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  GameplayFixture fixture;
  if (!fixture.create()) { fprintf(stderr, "Could not create isolated SD fixture\n"); return 1; }
  emuSetSdRoot(fixture.card.string().c_str());
  gameplayFixtureProvenance = RecoveryProvenance::MatchedFixture;
  rtcSetEpoch(1777777777);
  if (shot) {
    const bool recovery = !strcmp(shot, "recovery");
    if (recovery) nvs()["svcp_a"] = {0xff};
    setup();
#if TAMAPOKE_PERSONAL_TEST
    if (!recovery && !consentForSmoke()) return 1;
#endif
    if (strcmp(shot, "starter") && !recovery) {
      onTap(233, 138);  // Kanto
      onTap(233, 145);  // Bulbasaur
      for (int tap = 0; tap < 3; ++tap) onTap(233, 182);
      if (pet.isEgg()) return 1;
      pet.feedCandy();
      if (!pet.saveCritical()) return 1;
      render();
      if (!strncmp(shot, "farm-", 5)) {
        extern void emuAdvanceMs(uint32_t);
        const bool empty = !strcmp(shot, "farm-empty") || !strcmp(shot,"farm-seeds");
        const bool partial = !strcmp(shot, "farm-partial");
        const bool growing = !strcmp(shot, "farm-growing");
        const int plots = empty ? 0 : partial ? 3 : 6;
        for (int i=0; i<plots; ++i) {
          PartyMon m{};
          const uint8_t dex[] = {1,4,7,2,5,8};
          m.dex=dex[i]; m.level=8;
          uint64_t id=0; uint16_t exp=0;
          if (!gameplayPersistence.captureWild(m,id,false,exp) ||
              !gameplayPersistence.editStorage(OwnershipOperation::Deposit,0).committed() ||
              gameplayPersistence.farmAction(FarmAction::Assign,i,id)!=FarmResult::Ok) return 1;
        }
        onSwipe(-1); onSwipe(-1);
        for (int i=0;i<plots;++i) {
          onTap(113+120*(i%3),161+113*(i/3));
          onTap(233,165);
          onTap(233,165+70*(i%3));
          if (!gameplayPersistence.farmView().plots[i].crop) return 1;
        }
        emuAdvanceMs(empty ? 0 : partial ? 4000 : growing ? 750000 : 7201000);
        if (!strcmp(shot,"farm-crew")) { onTap(113,161); onTap(233,235); }
        if (!strcmp(shot,"farm-seeds")) { onTap(113,161); onTap(233,165); }
        if (!strcmp(shot,"farm-plot")) onTap(113,161);
        if (!strcmp(shot,"farm-away")) {
          const auto id=gameplayPersistence.farmView().plots[0].worker;
          onTap(233,415);
          if (!gameplayPersistence.editStorage(OwnershipOperation::Withdraw,0,id).committed()) return 1;
          onSwipe(-1); onSwipe(-1); emuAdvanceMs(3000);
        }
        if (!strcmp(shot,"farm-basket")) {
          pet.update(millis());
          for (int i=0; i<3; ++i) { onTap(113+120*i,161); onTap(233,165); }
          onTap(233,362);
        }
      } else if (!strcmp(shot,"route-gym")) {
        onSwipe(1); onTap(233,138); onTap(233,130); onTap(300,370);
        if (!battleOpen) return 1;
      } else if (!strcmp(shot,"route-explore")) {
        onSwipe(1); onTap(301,358); onTap(233,320);
        if (!battleOpen) return 1;
      } else if (!strncmp(shot,"habitat-",8)) {
        extern uint8_t homeSceneId(int);
        static const uint8_t expected[] = {0,3,1,6,2,5,7,8,9,10,11,12,4,13,14,15,16,17};
        if (homeSceneId(-1) || homeSceneId(0) || homeSceneId(DEX_COUNT+1)) return 1;
        int chosen = 0, type = atoi(shot+8);
        for (int id=1; id<=DEX_COUNT; ++id) {
          const auto &entry = DEX_TBL[id];
          if (entry.type1>=18 || homeSceneId(id)!=expected[entry.type1] || entry.biome>=6) return 1;
          if (entry.type1==type && !chosen) chosen=id;
        }
        if (!chosen) return 1;
        extern void ensureMon();
        pet.speciesId=chosen;
        ensureMon();
        pet.lastSeenEpoch=(shot[strlen(shot)-1]=='n'?22:12)*3600;
      } else if (!strcmp(shot,"route-day")) {
        pet.lastSeenEpoch = 12 * 3600;
      } else if (!strncmp(shot, "tide-", 5) && strlen(shot)==8) {
        int id = 1;
        while (id <= DEX_COUNT && DEX_TBL[id].biome != shot[5]-'0') ++id;
        if (id > DEX_COUNT) return 1;
        pet.lastSeenEpoch = (shot[6]=='n' ? 22 : 12)*3600;
        if (shot[7]=='w') startWildBattle(id, 7);
        else startBattle(id, 7);
      } else if (!strncmp(shot, "mart-", 5)) {
        if (strcmp(shot,"mart-low")) for (int n=0; n<10; ++n) gameplayPersistence.recordSteps(240);
        onSwipe(1); onSwipe(1);
        if (!strcmp(shot,"mart-page")) onTap(356,370);
        else {
          onTap(210,173);
          if (!strcmp(shot,"mart-buy")) onTap(233,230);
        }
      } else if (!strcmp(shot, "mart")) {
        gameplayPersistence.recordSteps(240);
        onSwipe(1); onSwipe(1);
      } else if (!strcmp(shot, "menu")) onTap(233, 43);
      else if (!strcmp(shot, "clock")) { onTap(233, 43); onTap(233, 228); }
      else if (!strncmp(shot, "terminal-", 9)) {
        bool team = !strcmp(shot, "terminal-team");
        for (int i=0; i<(team ? 6 : 8); ++i) {
          PartyMon m{}; m.dex=i+1; m.level=i+9; m.shiny=i==2;
          uint64_t id=0; uint16_t exp=0;
          if (!gameplayPersistence.captureWild(m,id,false,exp)) return 1;
          if (!team && !gameplayPersistence.editStorage(OwnershipOperation::Deposit,0).committed()) return 1;
        }
        onSwipe(-1);
        if (!team) {
          onTap(233,344); render();
          if (collectionPageCount!=6 || !collectionPageMore) return 1;
          if (!strcmp(shot,"terminal-next")) {
            onSwipe(-1); render();
            if (collectionPageCount!=2 || collectionPageMore) return 1;
          }
        }
      }
      else if (!strncmp(shot,"library-",8)) {
        playerOpen=true; playerPage=0; render();
        onTap(233,108);
        if (!strcmp(shot,"library-next")) onSwipe(-1);
        if (!strcmp(shot,"library-last")) onSwipe(1);
        if (!strcmp(shot,"library-pick")) { onSwipe(-1); onTap(102,140); }
      }
      else if (!strncmp(shot, "portrait-", 9)) {
        playerOpen = true; playerPage = 0;
        const int taps = atoi(shot + 9);
        const int initial = pet.avatar;
        for (int i=0; i<taps; ++i) onTap(233, 108);
        if (pet.avatar != (initial+taps)%8) return 1;
      }
      else if (!strcmp(shot, "party-hub")) onSwipe(-1);
      else if (!strcmp(shot, "box")) { onSwipe(-1); onTap(233, 344); }
      else if (!strcmp(shot, "explore")) { onSwipe(1); onTap(301, 358); }
      else if (!strcmp(shot, "gyms")) { onSwipe(1); }
      else if (!strcmp(shot, "battle-art")) startBattle(9, 5);
      else if (!strcmp(shot, "battle-level") || !strcmp(shot, "home-level")) {
        pet.ageMinutes = 49 * MINUTES_PER_LEVEL;
        pet.battleExp = 0;
        if (!strcmp(shot, "battle-level")) startWildBattle(10, 7);
      } else if (!strcmp(shot, "battle-reward")) {
        startWildBattle(10, 1);
        btlFoe.hp = 1;
        memset(btlFoe.moves, 0, sizeof(btlFoe.moves));
        btlYou.moves[0] = MV_TACKLE;
        battleTap(130, 292); battleTap(130, 292);
      } else if (!strcmp(shot, "training-max")) {
        pet.ageMinutes = 99 * MINUTES_PER_LEVEL;
        pet.battleExp = 0;
        pet.trAtk = pet.trMaxAtk(); pet.trDef = pet.trMaxDef(); pet.trSpe = pet.trMaxSpe();
        trainOpen = true;
      } else if (!strcmp(shot, "battle-switch-2")) {
        for (uint8_t i = 0; i < PARTY_SLOTS; ++i) {
          PartyMon mon; mon.dex = 10 + i; mon.level = 9 + i;
          mon.ivAtk = mon.ivDef = mon.ivSpe = mon.ivHp = 20;
          mon.moves[0] = MV_TACKLE;
          uint64_t id = 0;
          uint16_t exp = 0;
          if (!gameplayPersistence.captureWild(mon, id, false, exp)) return 1;
        }
        startWildBattle(25, 9);
        battleTap(130, 345); battleTap(325, 397);
      }
      else if (!strncmp(shot, "profile-", 8)) {
        playerOpen=true; playerPage=0;
        for (uint8_t i=0;i<5;++i) pet.winBadge(0,i,false);
        pet.winBadge(0,0,true);
        for (int i=0;i<atoi(shot+8);++i) onSwipe(-1);
        if (!playerOpen || playerPage!=atoi(shot+8)) return 1;
      }
      else if (!strcmp(shot, "trial-art")) {
        playerOpen = true; playerPage = 7;
        for (uint8_t i=0; i<TRAINER_GYMS; ++i) pet.winBadge(6,i,false);
      }
      else if (!strcmp(shot, "ladder")) { onSwipe(1); onTap(233, 138); }
      render();
    }
    loop();
    if (!gameplayPersistence.canMutate() && !recovery) return 1;
    writePPM(shotOut);
    return 0;
  }
#elif TAMAPOKE_AUTHORITY_BOOT
  nvsLoad(save);
  if (shot) { setup(); writePPM(shotOut); return 0; }
#else
  if (shot) return shotMode(shot, shotOut, shotLvl, shotIv, shotDex);   // headless: no SDL at all
  g_crashFile = std::string(save) + ".crash";
  crashRestore();     // a simulated panic left its breadcrumb here
  nvsLoad(save);
#endif

  if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  SDL_Window *win = SDL_CreateWindow("TamaPoke (emulator)", SDL_WINDOWPOS_CENTERED,
                                     SDL_WINDOWPOS_CENTERED, PANEL * scale, PANEL * scale,
                                     SDL_WINDOW_ALLOW_HIGHDPI);
  SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : nullptr;
  if (win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
  SDL_Texture *tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888,
                                            SDL_TEXTUREACCESS_STREAMING, PANEL, PANEL) : nullptr;
  if (!tex) {
    fprintf(stderr, "SDL renderer: %s\n", SDL_GetError());
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 1;
  }

#if TAMAPOKE_AUTHORITY_GAMEPLAY
  puts("TamaPoke emulator — isolated checkpoint gameplay");
#elif TAMAPOKE_AUTHORITY_BOOT
  printf("TamaPoke emulator — read-only boot authority preview.\n");
#else
  printf("TamaPoke emulator — click to touch, drag to swipe, hold 3s to release.\n");
  printf("Type serial commands here (STATS, IV 31 31 31 31, EGG 150 1, LVL 73, WIPE...)\n");
  printf("Time scale x%u (suspended while you touch). Ctrl-C or close the window to quit.\n\n",
         emuTimeScale());
#endif

  setup();
#if TAMAPOKE_PERSONAL_TEST
  if (frameLimit && !consentForSmoke()) return 1;
#endif

  bool run = true;
  unsigned frames = 0, presented = 0;
  std::vector<uint32_t> px(PANEL * PANEL);
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) run = false;
      // Every mouse event pulses the touch INT, the way the CST9217 does on the
      // board. The sketch ignores the panel entirely until that fires.
      else if (e.type == SDL_MOUSEBUTTONDOWN) {
        g_touchX = e.button.x / scale; g_touchY = e.button.y / scale; g_touchDown = true;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEBUTTONUP) {
        g_touchDown = false;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEMOTION && g_touchDown) {
        g_touchX = e.motion.x / scale; g_touchY = e.motion.y / scale;
        emuFireInterrupt();
      } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) run = false;
    }
#if !TAMAPOKE_AUTHORITY_BOOT || TAMAPOKE_AUTHORITY_GAMEPLAY
    pumpStdin();
#endif
    loop();

    if (gfx && gfx->frameReady) {
      gfx->frameReady = false;
      const uint16_t *fb = gfx->buffer();
      for (int y = 0; y < PANEL; y++)
        for (int x = 0; x < PANEL; x++) {
          uint16_t c = fb[y * PANEL + x];
          uint32_t r = ((c >> 11) & 31) * 255 / 31;
          uint32_t g = ((c >> 5) & 63) * 255 / 63;
          uint32_t b = (c & 31) * 255 / 31;
          // dim what falls outside the round panel: those pixels exist in the
          // framebuffer but are not visible on the real hardware
          int dx = x - 233, dy = y - 233;
          if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }
          px[y * PANEL + x] = (r << 16) | (g << 8) | b;
        }
      SDL_UpdateTexture(tex, nullptr, px.data(), PANEL * 4);
      SDL_RenderCopy(ren, tex, nullptr, nullptr);
      SDL_RenderPresent(ren);
      ++presented;
    }
    if (frameLimit && ++frames >= frameLimit) break;
    SDL_Delay(5);
  }

#if !TAMAPOKE_AUTHORITY_BOOT
  nvsSave(save);
  printf("\nemu: state saved to %s\n", save);
#endif
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  if (frameLimit) {
    printf("SDL smoke: %u loop iterations, %u presented frames\n", frames, presented);
    if (!presented || frames != frameLimit) return 1;
  }
  return 0;
}
