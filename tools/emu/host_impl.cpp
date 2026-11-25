// Host versions of the three hardware modules. The sprite loader is the real
// TPK2/TPTH parser, just reading from a directory instead of the SD card.
#include "Arduino.h"
#include "sdmon.h"
#include "rtcbat.h"
#include "audio.h"
#include "linknow.h"
#include "collection.h"
#include "boot_authority.h"
#if TAMAPOKE_AUTHORITY_BOOT
#include <SD_MMC.h>
#endif
#include <cstdio>
#include <string>
#include <vector>

// Baked in by build.sh from the repo location; --sprites <dir> overrides it.
#ifndef SPRITE_DIR
#define SPRITE_DIR "../sdcard/mons"
#endif
static std::string g_spriteDir = SPRITE_DIR;
#if TAMAPOKE_AUTHORITY_GAMEPLAY
static bool g_externalSprites = false;
void emuSetSpriteDir(const char *d) { g_spriteDir = d; g_externalSprites = true; }
#else
void emuSetSpriteDir(const char *d) { g_spriteDir = d; }
#endif

bool sdReady = true;
bool sdDirty = false;
// The firmware rescans region art when a pack lands over PUT. There is no card
// here and no PUT path, so the flag never sets and the scan is a no-op -- but both
// symbols are referenced from loop(), so they have to exist to link.
bool sdArtDirty = false;
#if TAMAPOKE_AUTHORITY_GAMEPLAY
uint16_t sdInstalledRegionArt = 0;
bool sdSpeciesArtwork(int16_t dex) {
  if (!sdReady || dex < 1 || dex > DEX_COUNT) return false;
  char path[24];
  snprintf(path, sizeof(path), "/mons/p%03u.bin", static_cast<unsigned>(dex));
  File sprite = SD_MMC.open(path, FILE_READ);
  uint8_t header[7];
  if (sprite) return sprite.read(header, sizeof(header)) == sizeof(header) && sdPmdHeader(header, sprite.size());
  if (!g_externalSprites) return false;
  FILE *fixture = fopen((g_spriteDir + (path + 5)).c_str(), "rb");
  if (!fixture) return false;
  const size_t read = fread(header, 1, sizeof(header), fixture);
  const bool sized = fseek(fixture, 0, SEEK_END) == 0;
  const long size = sized ? ftell(fixture) : -1;
  fclose(fixture);
  return read == sizeof(header) && size > 0 && sdPmdHeader(header, static_cast<size_t>(size));
}

void sdScanRegionArt(bool) {
  sdInstalledRegionArt = sdReady ? sdPmdRegionMask(sdSpeciesArtwork) : 0;
}
#else
void sdScanRegionArt(bool) {}
#endif
bool sdBackupActive = false;
void (*emuBackupPoll)(uint32_t) = nullptr;
void sdBackupPoll(uint32_t now) { if (emuBackupPoll) emuBackupPoll(now); }
SdThumbs thumbs;

static uint8_t *slurp(const std::string &path, uint32_t *size) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n <= 0) { fclose(f); return nullptr; }
  uint8_t *b = (uint8_t *)malloc(n);
  if (!b || fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return nullptr; }
  fclose(f);
  *size = (uint32_t)n;
  return b;
}

bool PmdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  char p[20];
  snprintf(p, sizeof(p), "/p%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  uint32_t size = 0;
  blob = slurp(g_spriteDir + p, &size);
  if (!blob && shiny) {
    snprintf(p, sizeof(p), "/p%03u.bin", (unsigned)dexNum);
    blob = slurp(g_spriteDir + p, &size);
  }
  if (!blob) return false;
  if (size < 7 || memcmp(blob, "TPK2", 4) != 0) { unload(); return false; }

  uint8_t nActs = blob[4];
  memcpy(&palCount, blob + 5, 2);
  if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
  memcpy(pal, blob + 7, palCount * 2);

  const uint8_t *q = blob + 7 + palCount * 2, *end = blob + size;
  for (uint8_t i = 0; i < nActs && q + 4 <= end; i++) {
    uint8_t id = q[0], w = q[1], h = q[2], nf = q[3];
    q += 4;
    if (id >= PMD_NACTS || nf > 24) { unload(); return false; }
    uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
    if (w == 0 || h == 0 || nf == 0 || q + bytes > end) { unload(); return false; }
    PmdAct &a = acts[id];
    a.w = w; a.h = h; a.frames = nf;
    for (uint8_t k = 0; k < nf; k++) { a.ms[k] = q[0] | (q[1] << 8); q += 2; }
    if (!pmdActTimed(a)) { unload(); return false; }
    a.data = q;
    q += (uint32_t)w * h * nf;
    uint8_t base = 1;
    for (uint8_t f = 0; f < nf; f++) {
      const uint8_t *fr = a.data + (uint32_t)f * w * h;
      for (int r = h - 1; r >= 0; r--) {
        bool any = false;
        for (int c = 0; c < w && !any; c++) if (fr[r * w + c] != 0xFF) any = true;
        if (any) { if (r + 1 > base) base = r + 1; break; }
      }
    }
    a.base = base;
  }
  dex = dexNum;
  loaded = true;
  return true;
}

void PmdMon::unload() {
  if (blob) { free(blob); blob = nullptr; }
  for (auto &a : acts) { a.w = a.h = a.frames = a.base = 0; a.data = nullptr; }
  loaded = false;
}

bool SdThumbs::load() {
  clear();
  data = slurp(g_spriteDir + "/thumbs.bin", &size);
  if (!data) { Serial.println("emu: no thumbs.bin"); return false; }
  if (!acceptHeader()) { clear(); return false; }
  Serial.printf("emu: thumbnails loaded: %u\n", count);
  return true;
}

bool SdMon::load(int16_t, bool) { return false; }   // legacy TPK1 path unused
void SdMon::unload() { if (data) { free(data); data = nullptr; } loaded = false; }
bool sdBegin() {
  Serial.printf("emu: sprites from %s\n", g_spriteDir.c_str());
  collection.begin();
  return true;
}
#if TAMAPOKE_AUTHORITY_BOOT
void emuSetSdRoot(const char *path) { SimSd::root = path; }
bool sdMount() { return sdReady = SD_MMC.cardType() != CARD_NONE; }
#endif
bool sdSerialCommand(const String &) { return false; }

// --- RTC / battery / PMU ---
static uint32_t g_epoch = 0;
static bool g_rtcSet = false;
bool rtcBegin() { return true; }
uint32_t rtcEpoch() { return g_epoch + millis() / 1000; }
uint32_t rtcReadVerifiedEpoch() { return g_rtcSet ? rtcEpoch() : 0; }
void rtcSetEpoch(uint32_t e) { g_rtcSet = e != 0; g_epoch = e - millis() / 1000; }
bool batBegin() { return true; }
void pmuEnablePanel() {}
int batPercent() { return 87; }
bool batCharging() { return false; }
bool usbPresent() { return true; }
void pwrSetup() {}
bool emuPowerKey = false, emuPowerLong = false;
PowerSample emuPowerSample{true, 1, 4000, 87, 1, 0, 4100, 5000, 5, 0};
bool pwrShortPressed() { const bool p = emuPowerKey; emuPowerKey = false; return p; }
bool pwrLongPressed() { const bool p = emuPowerLong; emuPowerLong = false; return p; }
const PowerSample &powerSample() { emuPowerSample.sampledAt = (millis() / 5000) * 5000; return emuPowerSample; }
unsigned emuPowerBoots = 0;
unsigned emuPowerOffEvents = 0, emuPowerWakeEvents = 0;
void powerBoot() { ++emuPowerBoots; }
void powerScreenEvent(bool off) { if (off) ++emuPowerOffEvents; else ++emuPowerWakeEvents; }
void powerStatus(bool off, uint8_t brightness) {
  Serial.printf("POWER STATUS pmu=emulated usb=%d battery=%d vbat_mV=%d pct=%d screen=%s brightness=%u uptime_ms=%lu\n",
    emuPowerSample.usb, emuPowerSample.battery, emuPowerSample.millivolts, emuPowerSample.percent,
    off ? "off" : "on", brightness, (unsigned long)millis());
}
void audioRuntimeIdle(bool) {}

// --- audio (silent) ---
void audioBegin() {}
void sfxPlay(uint8_t) {}
// no radio here; the protocol itself is exercised by tests/link_test.cpp
struct Link;
// No radio here at all, which is why lossy_test drives Link directly instead
// of going through this.
bool linkNowBegin(Link *) { return false; }
void linkNowEnd() {}
bool linkNowUp() { return false; }
void linkNowPoll() {}
static LinkNowStats gNoStats;
const LinkNowStats &linkNowStats() { return gNoStats; }
// audio is silent here, but the sketch calls these, so they have to exist
static uint8_t g_emuVol = 7, g_emuMusic = 0;
static bool g_emuSound = true;
void audioMusic(uint8_t id) { g_emuMusic = id; }
void audioSetVolume(uint8_t v) { g_emuVol = v > 10 ? 10 : v; }
uint8_t audioVolume() { return g_emuVol; }
void audioSetEnabled(bool on) { (void)on; }
bool audioEnabled() { return g_emuSound; }
void audioRestoreSettings(bool enabled, uint8_t volume) { g_emuSound = enabled; g_emuVol = volume; }

// Why the last run ended. The tests link this file but not main_sdl.cpp, so the
// state lives here and the GUI sets it after reading a simulated crash.
static int g_resetReason = ESP_RST_POWERON;
esp_reset_reason_t emuResetReason() { return g_resetReason; }
void emuSetResetReason(int r) { g_resetReason = r; }
