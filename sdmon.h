#pragma once
#include <Arduino.h>
#include <ctype.h>
#include <string.h>
#include "authority_config.h"
#include "dex.h"
#include "noart.h"

inline bool spritePixelsValid(const uint8_t *data, uint32_t size, uint16_t colors) {
  for (uint32_t i = 0; i < size; ++i)
    if (data[i] != 255 && data[i] >= colors) return false;
  return true;
}

// Sprite animado TPK1 (formato heredado, camino de respaldo). El proyecto usa
// PMD/TPK2 (PmdMon) para todo; esta ruta queda inactiva si no hay NNN.bin en la SD.
// Los datos indexados viven en PSRAM; la paleta es RGB565.
struct SdMon {
  bool loaded = false;
  uint16_t w = 0, h = 0, frames = 0, frameMs = 100;
  uint8_t scale = 2;       // factor de zoom entero al dibujar
  uint16_t palCount = 0;
  uint16_t pal[256];
  uint8_t *data = nullptr;  // frames * w * h indices (0xFF = transparente)

  bool load(int16_t dexNum, bool shiny = false);
  void unload();
};

// acciones de los sprites PMD (formato TPK2)
enum : uint8_t {
  PMD_IDLE = 0, PMD_WALKL, PMD_WALKR, PMD_SLEEP, PMD_EAT, PMD_HURT,
  PMD_ATTACK, PMD_POSE, PMD_HOP, PMD_NOD, PMD_BREATH, PMD_SIT,
  PMD_NACTS
};

struct PmdAct {
  uint8_t w = 0, h = 0, frames = 0;
  uint8_t base = 0;  // fila+1 del pixel mas bajo (anclar por los pies, no el lienzo)
  uint16_t ms[24];
  const uint8_t *data = nullptr;  // frames * w * h en el blob
};

inline bool pmdActTimed(const PmdAct &action) {
  if (action.frames > 24) return false;
  for (uint8_t i = 0; i < action.frames; ++i)
    if (action.ms[i]) return true;
  return false;
}

// sprite PMD multi-accion cargado de la SD a PSRAM
struct PmdMon {
  bool loaded = false;
  // WHICH species is actually in here. It exists so a test can prove the file
  // that got opened matches the dex that was asked for: dexNum was a uint8_t,
  // so every species past 255 wrapped -- 258 MARSHTOMP loaded p002.bin and a
  // Hoenn creature appeared on screen as IVYSAUR.
  int16_t dex = 0;
  uint16_t palCount = 0;
  uint16_t pal[256];
  uint8_t *blob = nullptr;
  PmdAct acts[PMD_NACTS];

  bool load(int16_t dexNum, bool shiny = false);
  void unload();
  bool decode(int16_t dexNum, uint32_t size) {
    if (!blob || size < 7 || size > 3UL * 1024 * 1024 || memcmp(blob, "TPK2", 4)) { unload(); return false; }
    dex = dexNum;                  // what is actually in here, for the tests
    uint8_t nActs = blob[4];
    memcpy(&palCount, blob + 5, 2);
    if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
    memcpy(pal, blob + 7, palCount * 2);

    const uint8_t *p = blob + 7 + palCount * 2;
    const uint8_t *end = blob + size;
    if (!nActs || nActs > PMD_NACTS || !palCount) { unload(); return false; }
    for (uint8_t i = 0; i < nActs; i++) {
      if (end-p < 4) { unload(); return false; }
      uint8_t id = p[0], w = p[1], h = p[2], nf = p[3];
      p += 4;
      if (id >= PMD_NACTS || acts[id].frames || nf > 24) { unload(); return false; }
      // valida que ms[] y los datos del frame caben en el blob (archivo truncado)
      uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
      if (w == 0 || h == 0 || nf == 0 || bytes > (uint32_t)(end-p)) { unload(); return false; }
      PmdAct &a = acts[id];
      a.w = w;
      a.h = h;
      a.frames = nf;
      for (uint8_t k = 0; k < nf; k++) {
        a.ms[k] = p[0] | (p[1] << 8);
        p += 2;
      }
      if (!pmdActTimed(a)) { unload(); return false; }
      if (!spritePixelsValid(p, (uint32_t)w*h*nf, palCount)) { unload(); return false; }
      a.data = p;
      p += (uint32_t)w * h * nf;
      // fila mas baja con contenido en cualquier frame: anclar por los pies
      uint8_t base = 1;
      for (uint8_t f = 0; f < nf; f++) {
        const uint8_t *fr = a.data + (uint32_t)f * w * h;
        for (int r = h - 1; r >= 0; r--) {
          bool any = false;
          for (int c = 0; c < w && !any; c++)
            if (fr[r * w + c] != 0xFF) any = true;
          if (any) { if (r + 1 > base) base = r + 1; break; }
        }
      }
      a.base = base;
    }
    if (p != end || !acts[PMD_IDLE].frames) { unload(); return false; }
    loaded = true;
    return true;
  }
  bool has(uint8_t a) const { return loaded && a < PMD_NACTS && acts[a].frames > 0; }
};

// miniaturas de la galeria (thumbs.bin entero en PSRAM)
struct SdThumbs {
  bool loaded = false;
  uint8_t *data = nullptr;
  uint32_t size = 0;
  uint16_t count = 0;
  bool load();
  void clear() {
    free(data);
    data = nullptr;
    size = count = 0;
    loaded = false;
  }
  bool acceptHeader() {
    if (!data || size < 6 || memcmp(data, "TPTH", 4)) return false;
    memcpy(&count, data + 4, 2);
    loaded = count <= DEX_COUNT && 6u + 4u * count <= size;
    return loaded;
  }
  const uint8_t *get(int16_t dex) const {
    if (!loaded || dex < 1 || dex > count) return nullptr;
    uint32_t offset;
    memcpy(&offset, data + 6 + 4u * (dex - 1), 4);
    if (offset < 6u + 4u * count || offset > size || size - offset < 3) return nullptr;
    const uint8_t *entry = data + offset;
    const uint32_t bytes = 3u + 2u * entry[2] + (uint32_t)entry[0] * entry[1];
    if (!entry[0] || !entry[1] || !entry[2] || entry[0]>40 || entry[1]>40 || bytes>size-offset) return nullptr;
    return entry;
  }
};
extern SdThumbs thumbs;

bool sdBegin();                 // monta la SD (SDMMC 1-bit), true si hay tarjeta
bool sdMount(bool remount = false);                 // mount without formatting, mkdir, probes or recovery
// The three species sdScanRegionArt() looks for to decide a region's pack is on
// the card. Inline and free of any SD dependency so the tests can check them --
// A PROBE MUST LAND ON A SPECIES THAT IS ACTUALLY PACKED. Alola's midpoint is
// 765 ORANGURU, which SpriteCollab has no sprite for, so p765.bin exists in no
// pack and the region reported NEEDS PACK however completely it was installed.
// i is 0..2: the first, middle and last packed species of the region.
static inline int16_t sdRegionProbe(uint8_t r, uint8_t i) {
  const RegionInfo &rg = REGIONS[r % REGION_COUNT];
  int16_t want = (i == 0) ? rg.lo : (i == 1) ? (int16_t)((rg.lo + rg.hi) / 2) : rg.hi;
  for (int16_t d = want; d <= rg.hi; d++) if (speciesHasArt(d)) return d;
  for (int16_t d = want; d >= rg.lo; d--) if (speciesHasArt(d)) return d;
  return want;                      // a region with no art at all cannot happen
}

// Narrows gRegionArt to the packs actually present. `verbose` logs one line per
// region, which is what the boot report wants; the runtime rescan passes false so
// its output cannot interleave with the PUT transfer protocol the host is parsing.
void sdScanRegionArt(bool verbose = true);
#if TAMAPOKE_AUTHORITY_GAMEPLAY
bool sdSpeciesArtwork(int16_t dex);


#endif
bool sdSerialCommand(const String &line);  // PUT/LS por USB; true si la maneja
// A USB backup session is read-only and pauses gameplay SD writers. It expires
// after inactivity so a disconnected cable cannot leave the game locked.
extern bool sdBackupActive;
void sdBackupPoll(uint32_t nowMs);
// Legacy PUT is intentionally limited to one plain filename under /mons.
// Keeping this pure makes the collection-path guard host-testable.
static inline bool sdPutPathAllowed(const String &path) {
  if (!path.startsWith("/mons/") || path.length() <= 6) return false;
  const char *p = path.c_str() + 6;
  if (!strcmp(p, ".") || strstr(p, "..")) return false;
  for (; *p; p++)
    if (!(isalnum((unsigned char)*p) || *p == '.' || *p == '_' || *p == '-'))
      return false;
  return true;
}
extern bool sdReady;
extern bool sdDirty;  // true tras recibir archivos: recargar sprite
// A region's pack can arrive AFTER the card was mounted -- the web installer
// streams it over PUT into the running firmware -- and gRegionArt was computed
// once in sdBegin(). Without this the region stayed locked reading NEEDS PACK
// until the board was rebooted, which looked exactly like the download failing.
// The main loop rescans when this is set; the transfer itself is never delayed.
extern bool sdArtDirty;
