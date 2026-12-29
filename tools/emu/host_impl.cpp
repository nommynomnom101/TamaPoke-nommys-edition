// Host versions of the three hardware modules. The sprite loader is the real
// TPK2/TPTH parser, just reading from a directory instead of the SD card.
#include "Arduino.h"
#include "sdmon.h"
#include "portrait_pack.h"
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
bool sdSpeciesArtwork(int16_t dex) {
  if (!sdReady || dex < 1 || dex > DEX_COUNT) return false;
  PmdMon candidate;
  const bool ok = candidate.load(dex);
  candidate.unload();
  return ok;
}

void sdScanRegionArt(bool) {}
#else
void sdScanRegionArt(bool) {}
#endif
bool sdBackupActive = false;
void (*emuBackupPoll)(uint32_t) = nullptr;
void sdBackupPoll(uint32_t now) { if (emuBackupPoll) emuBackupPoll(now); }
SdThumbs thumbs;
PortraitPack portraits;
TrainerLibrary trainerLibrary;
struct HostTrainerFile {
  FILE *fp=fopen((g_spriteDir+"/portraits.bin").c_str(),"rb");
  ~HostTrainerFile() { if (fp) fclose(fp); }
  operator bool() const { return fp!=nullptr; }
  bool isDirectory() const { return false; }
  size_t size() { long pos=ftell(fp); fseek(fp,0,SEEK_END); auto n=ftell(fp); seek(pos); return n; }
  bool seek(size_t n) { return fseek(fp,n,SEEK_SET)==0; }
  size_t read(uint8_t *b,size_t n) { return fread(b,1,n,fp); }
};
bool readTrainerRows(unsigned index,TrainerRecord *out,unsigned count) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  if (!g_externalSprites) {
    File f=SD_MMC.open("/mons/portraits.bin",FILE_READ);
    return trainerLibrary.fetch(f,index,out,count);
  }
#endif
  HostTrainerFile f;
  return trainerLibrary.fetch(f,index,out,count);
}

static uint8_t *slurp(const std::string &path, uint32_t *size) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n <= 0 || n > 5 * 1024 * 1024) { fclose(f); return nullptr; }
  uint8_t *b = (uint8_t *)malloc(n);
  if (!b || fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return nullptr; }
  fclose(f);
  *size = (uint32_t)n;
  return b;
}

static uint8_t *readArt(const char *path, uint32_t *size) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  if (sdReady) {
    const std::string cardPath = std::string("/mons") + path;
    const auto load = [&](File file) -> uint8_t * {
      if (!file || file.isDirectory() || !file.size() || file.size() > 5UL * 1024 * 1024) return nullptr;
      const uint32_t n = file.size();
      uint8_t *bytes = (uint8_t *)malloc(n);
      if (!bytes || file.read(bytes, n) != n) { free(bytes); return nullptr; }
      *size = n;
      return bytes;
    };
    if (auto bytes = load(SD_MMC.open(cardPath.c_str(), FILE_READ))) return bytes;
    if (auto bytes = load(SD_MMC.open((cardPath + ".tp-old").c_str(), FILE_READ))) return bytes;
  }
  if (!g_externalSprites) return nullptr;
#endif
  return slurp(g_spriteDir + path, size);
}

bool PmdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  char p[20];
  snprintf(p, sizeof(p), "/p%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  uint32_t size = 0;
  blob = readArt(p, &size);
  if (!blob && shiny) {
    snprintf(p, sizeof(p), "/p%03u.bin", (unsigned)dexNum);
    blob = readArt(p, &size);
  }
  if (!blob) return false;
  return decode(dexNum, size);
}

void PmdMon::unload() {
  if (blob) { free(blob); blob = nullptr; }
  for (auto &a : acts) { a.w = a.h = a.frames = a.base = 0; a.data = nullptr; }
  loaded = false;
}

bool SdThumbs::load() {
  clear();
  portraits.valid = false;
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  trainerLibrary.count=0;
  if (sdReady) {
    File f=SD_MMC.open("/mons/portraits.bin", FILE_READ);
    if (f && f.size()==668) portraits.read(f);
    else TrainerLibrary::scan(f,&trainerLibrary);
  }
  if (g_externalSprites)
#endif
  {
    HostTrainerFile pack;
    TrainerLibrary::scan(pack,&trainerLibrary);
    FILE *f = fopen((g_spriteDir + "/portraits.bin").c_str(), "rb");
    if (f) {
      if (fread(portraits.bytes, 1, sizeof(portraits.bytes), f) == sizeof(portraits.bytes)
          && fgetc(f) == EOF && !ferror(f)) portraits.validate();
      fclose(f);
    }
  }
  data = readArt("/thumbs.bin", &size);
  if (!data) { Serial.println("emu: no thumbs.bin"); return false; }
  if (!acceptHeader()) { clear(); return false; }
  Serial.printf("emu: thumbnails loaded: %u\n", count);
  return true;
}

bool SdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  char path[20];
  snprintf(path, sizeof(path), "/%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  uint32_t size = 0;
  data = readArt(path, &size);
  if (!data && shiny) {
    snprintf(path, sizeof(path), "/%03u.bin", (unsigned)dexNum);
    data = readArt(path, &size);
  }
  if (!data) return false;
  if (size < 14 || memcmp(data, "TPK1", 4)) { unload(); return false; }
  memcpy(&w, data+4, 2); memcpy(&h, data+6, 2);
  memcpy(&frames, data+8, 2); memcpy(&frameMs, data+10, 2); memcpy(&palCount, data+12, 2);
  if (!w || w > 256 || !h || h > 256 || !frames || frames > 64 || !palCount || palCount > 256 ||
      size != 14u + 2u*palCount + (uint32_t)w*h*frames) { unload(); return false; }
  memcpy(pal, data+14, 2u*palCount);
  memmove(data, data+14+2u*palCount, (uint32_t)w*h*frames);
  if (!spritePixelsValid(data, (uint32_t)w*h*frames, palCount)) { unload(); return false; }
  scale = 200/h;
  if (scale < 2) scale = 2;
  if (scale > 5) scale = 5;
  loaded = true;
  return true;
}
void SdMon::unload() { if (data) { free(data); data = nullptr; } loaded = false; }
bool sdBegin() {
  Serial.printf("emu: sprites from %s\n", g_spriteDir.c_str());
  collection.begin();
  return true;
}
#if TAMAPOKE_AUTHORITY_BOOT
void emuSetSdRoot(const char *path) { SimSd::root = path; }
bool sdMount(bool) { return sdReady = SD_MMC.cardType() != CARD_NONE; }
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
