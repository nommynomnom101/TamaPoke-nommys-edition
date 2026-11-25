#include "sdmon.h"
#include "noart.h"
#include "pin_config.h"
#include "pet.h"   // gRegionArt, REGIONS -- the mask this narrows
#include "collection.h"
#include "sd_backup_walk.h"
#include <dirent.h>
#include <FS.h>
#include <SD_MMC.h>

bool sdReady = false;
bool sdDirty = false;
bool sdArtDirty = false;
#if TAMAPOKE_AUTHORITY_GAMEPLAY
uint16_t sdInstalledRegionArt = 0;
#endif
bool sdBackupActive = false;
static uint32_t sdBackupLastMs = 0;
static const uint32_t SD_BACKUP_TIMEOUT_MS = 120000UL;
SdThumbs thumbs;

void sdBackupPoll(uint32_t nowMs) {
  if (sdBackupActive && nowMs - sdBackupLastMs > SD_BACKUP_TIMEOUT_MS) {
    sdBackupActive = false;
    Serial.println("SDBACKUP TIMEOUT");
  }
}

static uint32_t crc32Step(uint32_t crc,const uint8_t *data,size_t n) {
  while(n--){crc^=*data++;for(uint8_t b=0;b<8;b++)crc=(crc>>1)^((crc&1)?0xEDB88320UL:0);}
  return crc;
}

static String pathHex(const char *path) {
  static const char H[]="0123456789ABCDEF";String out;
  if(!path)return out;out.reserve(strlen(path)*2);
  while(*path){uint8_t c=(uint8_t)*path++;out+=H[c>>4];out+=H[c&15];}
  return out;
}

static int hexNibble(char c) {
  if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;
  if(c>='a'&&c<='f')return c-'a'+10;return -1;
}

static bool decodeBackupPath(const String &hex,String &path) {
  if(!hex.length()||(hex.length()&1)||hex.length()>510)return false;
  path="";path.reserve(hex.length()/2);
  for(size_t i=0;i<(size_t)hex.length();i+=2){int a=hexNibble(hex[i]),b=hexNibble(hex[i+1]);
    if(a<0||b<0)return false;char c=(char)((a<<4)|b);if(!c)return false;path+=c;}
  return path.startsWith("/")&&!path.endsWith("/")&&path.indexOf("..")<0;
}

static bool fileCrc(File &f,uint32_t &size,uint32_t &crc) {
  size=(uint32_t)f.size();crc=0xFFFFFFFFUL;uint32_t got=0;uint8_t buf[1024];
  while(got<size){size_t want=min<size_t>(sizeof(buf),size-got);size_t n=f.read(buf,want);
    if(!n||n>want)return false;crc=crc32Step(crc,buf,n);got+=n;}
  crc^=0xFFFFFFFFUL;return got==size;
}

static bool walkBackupDir(const char *path,uint32_t &files,uint32_t &dirs,uint8_t depth) {
  // File::openNextFile() hides read/open errors behind an empty File, which
  // looks like EOF and would let a partial inventory report SDWALK DONE.
  const char *mount = SD_MMC.mountpoint();
  if(depth>16 || !mount) return false;
  String full = String(mount) + path;
  if(full.length()!=strlen(mount)+strlen(path)) return false;
  DIR *dir = opendir(full.c_str());
  if(!dir){Serial.printf("SDWALK ERR OPEN_DIR %s %d\n",pathHex(path).c_str(),errno);return false;}
  Serial.printf("D %s\n",pathHex(path).c_str());dirs++;
  bool ok = sdBackupEachEntry([&]() { return readdir(dir); }, [&](const dirent &entry) {
    if(!strcmp(entry.d_name,".") || !strcmp(entry.d_name,"..")) return true;
    bool root = !strcmp(path,"/");
    size_t length = strlen(path) + (root ? 0 : 1) + strlen(entry.d_name);
    if(length>255) return false;  // SDGET cannot represent a longer path.
    String child = String(path) + (root ? "" : "/") + entry.d_name;
    if(child.length()!=length) return false;
    if(entry.d_type==DT_DIR) return walkBackupDir(child.c_str(),files,dirs,depth+1);
    File f = SD_MMC.open(child,FILE_READ);
    uint32_t size=0,crc=0;
    if(!f || f.isDirectory() || !fileCrc(f,size,crc)) {
      Serial.printf("SDWALK ERR READ_FILE %s\n",pathHex(child.c_str()).c_str());
      return false;
    }
    Serial.printf("F %s %lu %08lX\n",pathHex(child.c_str()).c_str(),
                  (unsigned long)size,(unsigned long)crc);files++;
    return true;
  });
  int walkErr = errno;
  int closed = closedir(dir);
  if(!ok || closed!=0) {
    Serial.printf("SDWALK ERR DIR %s %d\n",pathHex(path).c_str(),ok ? errno : walkErr);
    return false;
  }
  return true;
}

bool PmdMon::load(int16_t dexNum, bool shiny) {
  // int16_t, NOT uint8_t. The dex reached 386 and this did not follow, so
  // everything from 256 up wrapped into Kanto: MARSHTOMP (258) opened
  // p002.bin and drew an IVYSAUR. Same trap that caught DexEntry::evolvesTo
  // and TrainerMon::dex when the expansion landed.
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  if (!sdReady) return false;

  char path[28];
  snprintf(path, sizeof(path), "/mons/p%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  File f = SD_MMC.open(path, FILE_READ);
  if (!f && shiny) {  // sin shiny PMD: usa el normal
    snprintf(path, sizeof(path), "/mons/p%03u.bin", (unsigned)dexNum);
    f = SD_MMC.open(path, FILE_READ);
  }
  if (!f) return false;

  uint32_t size = f.size();
  if (size < 7 || size > 3UL * 1024 * 1024) { f.close(); return false; }
  blob = (uint8_t *)ps_malloc(size);
  if (!blob || f.read(blob, size) != size || memcmp(blob, "TPK2", 4) != 0) {
    if (blob) { free(blob); blob = nullptr; }
    f.close();
    return false;
  }
  f.close();

  dex = dexNum;                  // what is actually in here, for the tests
  uint8_t nActs = blob[4];
  memcpy(&palCount, blob + 5, 2);
  if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
  memcpy(pal, blob + 7, palCount * 2);

  const uint8_t *p = blob + 7 + palCount * 2;
  const uint8_t *end = blob + size;
  for (uint8_t i = 0; i < nActs && p + 4 <= end; i++) {
    uint8_t id = p[0], w = p[1], h = p[2], nf = p[3];
    p += 4;
    if (id >= PMD_NACTS || nf > 24) { unload(); return false; }
    // valida que ms[] y los datos del frame caben en el blob (archivo truncado)
    uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
    if (w == 0 || h == 0 || nf == 0 || p + bytes > end) { unload(); return false; }
    PmdAct &a = acts[id];
    a.w = w;
    a.h = h;
    a.frames = nf;
    for (uint8_t k = 0; k < nf; k++) {
      a.ms[k] = p[0] | (p[1] << 8);
      p += 2;
    }
    if (!pmdActTimed(a)) { unload(); return false; }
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
  loaded = true;
  Serial.printf("cargado %s (%u KB)\n", path, size / 1024);
  return true;
}

void PmdMon::unload() {
  if (blob) {
    free(blob);
    blob = nullptr;
  }
  for (auto &a : acts) {
    a.w = a.h = a.frames = a.base = 0;
    a.data = nullptr;
  }
  loaded = false;
}

bool SdThumbs::load() {
  clear();
  if (!sdReady) return false;
  File f = SD_MMC.open("/mons/thumbs.bin", FILE_READ);
  if (!f) {
    Serial.println("sin thumbs.bin (galeria sin miniaturas)");
    return false;
  }
  size = f.size();
  data = (uint8_t *)ps_malloc(size);
  if (!data || f.read(data, size) != size || !acceptHeader()) {
    Serial.println("thumbs.bin invalido");
    clear();
    f.close();
    return false;
  }
  f.close();
  Serial.printf("miniaturas cargadas: %u (%u KB)\n", count, size / 1024);
  return true;
}

// Which regions actually have their sprite pack on the card.
//
// Three probes per region, not one: the realistic failure is a half-finished
// copy of a 100 MB pack, and a single probe would call that region present.
// Start, middle and end, so a copy that stopped partway fails the check.
//
// Legacy uses the scan for region selection. Hybrid uses it to prefer
// installed artwork for Explore encounters, with fallbacks in every region.
#if TAMAPOKE_AUTHORITY_GAMEPLAY
bool sdSpeciesArtwork(int16_t dex) {
  if (!sdReady || dex < 1 || dex > DEX_COUNT) return false;
  char path[24];
  snprintf(path, sizeof(path), "/mons/p%03u.bin", static_cast<unsigned>(dex));
  File sprite = SD_MMC.open(path, FILE_READ);
  uint8_t header[7];
  return sprite && !sprite.isDirectory() && sprite.read(header, sizeof(header)) == sizeof(header) &&
         sdPmdHeader(header, sprite.size());
}
#endif

void sdScanRegionArt(bool verbose) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  sdInstalledRegionArt = sdReady ? sdPmdRegionMask(sdSpeciesArtwork) : 0;
  if (verbose) Serial.printf("Installed Explore art mask: %04x\n", sdInstalledRegionArt);
#else
  if (!sdReady) return;                 // no card: leave every region enabled
  uint16_t mask = 0;
  for (uint8_t r = 0; r < REGION_COUNT; r++) {
    if (r == REGION_ALL) continue;      // derived from the others, never probed
    const RegionInfo &rg = REGIONS[r];
    const int16_t probe[3] = { sdRegionProbe(r, 0), sdRegionProbe(r, 1),
                               sdRegionProbe(r, 2) };
    bool all = true;
    for (int i = 0; i < 3 && all; i++) {
      char path[28];
      snprintf(path, sizeof(path), "/mons/p%03u.bin", (unsigned)probe[i]);
      File f = SD_MMC.open(path, FILE_READ);
      if (!f) all = false; else f.close();
    }
    if (all) mask |= (uint16_t)(1u << r);
    if (verbose)
      Serial.printf("art: %-6s %s\n", rg.name, all ? "si" : "NO (falta el pack)");
  }
  gRegionArt = mask;
#endif
}

bool sdMount() {
  SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_DATA);
  // Never format a player's card because mounting failed. A missing, damaged,
  // unsupported, or read-only filesystem must remain untouched for recovery.
  sdReady = SD_MMC.begin("/sdcard", true /* modo 1-bit */, false /* no format */);
  if (sdReady) {
    Serial.printf("SD montada: %llu MB\n", SD_MMC.cardSize() / (1024ULL * 1024ULL));
  } else {
    Serial.println("SD no detectada (el juego usa los sprites de flash)");
  }
  return sdReady;
}

bool sdBegin() {
  if (!sdMount()) return false;
  SD_MMC.mkdir("/mons");
  sdScanRegionArt();
  collection.begin();
  return true;
}

bool SdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  if (!sdReady) return false;

  char path[24];
  snprintf(path, sizeof(path), "/mons/%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  File f = SD_MMC.open(path, FILE_READ);
  if (!f && shiny) {  // sin variante shiny: usa la normal
    snprintf(path, sizeof(path), "/mons/%03u.bin", (unsigned)dexNum);
    f = SD_MMC.open(path, FILE_READ);
  }
  if (!f) {
    Serial.printf("no existe %s\n", path);
    return false;
  }

  char magic[4];
  uint16_t header[4];
  if (f.read((uint8_t *)magic, 4) != 4 || memcmp(magic, "TPK1", 4) != 0 ||
      f.read((uint8_t *)header, 8) != 8) {
    f.close();
    return false;
  }
  w = header[0];
  h = header[1];
  frames = header[2];
  frameMs = header[3];
  // acota dimensiones: evita size desbordado o absurdo con archivo corrupto
  if (f.read((uint8_t *)&palCount, 2) != 2 || palCount > 256 ||
      w == 0 || w > 256 || h == 0 || h > 256 || frames == 0 || frames > 64) {
    f.close();
    return false;
  }
  if (f.read((uint8_t *)pal, palCount * 2) != palCount * 2) {
    f.close();
    return false;
  }

  uint32_t size = (uint32_t)w * h * frames;
  data = (uint8_t *)ps_malloc(size);
  if (!data) {
    Serial.println("sin PSRAM para el sprite");
    f.close();
    return false;
  }
  uint32_t got = f.read(data, size);
  f.close();
  if (got != size) {
    Serial.printf("%s truncado (%u de %u)\n", path, got, size);
    unload();
    return false;
  }

  // zoom entero para que el bicho mida ~200 px de alto en pantalla
  scale = 200 / h;
  if (scale < 2) scale = 2;
  if (scale > 5) scale = 5;

  Serial.printf("cargado %s: %ux%u x%u frames @%ums, escala %u\n",
                path, w, h, frames, frameMs, scale);
  loaded = true;
  return true;
}

void SdMon::unload() {
  if (data) {
    free(data);
    data = nullptr;
  }
  loaded = false;
}

// ---------------------------------------------------------------------------
// Protocolo de carga por USB (para llenar la SD sin sacarla de la placa):
//   PUT <ruta> <bytes>\n  + datos crudos   -> "OK" ... "DONE"
//   LS\n                                   -> listado de /mons
//   COLL [offset] [limite]\n                  -> coleccion, solo lectura
// Usar con tools/send_sd.py
// ---------------------------------------------------------------------------

bool sdSerialCommand(const String &line) {
  if (line == "SDBEGIN") {
    if (!sdReady || SD_MMC.cardType() == CARD_NONE) { Serial.println("SDBEGIN ERR NO_SD"); return true; }
    if (sdBackupActive) { sdBackupLastMs=millis();Serial.println("SDBEGIN OK ACTIVE");return true; }
    sdBackupActive=true;sdBackupLastMs=millis();
    Serial.printf("SDBEGIN OK %08lX\n",(unsigned long)(millis()^(uint32_t)SD_MMC.cardSize()));
    return true;
  } else if (line == "SDEND") {
    bool was=sdBackupActive;sdBackupActive=false;
    Serial.println(was?"SDEND OK":"SDEND ERR NOT_ACTIVE");return true;
  } else if (line == "SDFINISH") {
    if(!sdBackupActive){Serial.println("SDFINISH ERR NOT_ACTIVE");return true;}
    // Keep gameplay frozen until esptool resets into the bootloader. If that
    // never happens, the ordinary inactivity timeout safely releases the lock.
    sdBackupLastMs=millis();Serial.println("SDFINISH OK HOLD_FOR_RESET");return true;
  } else if (line == "SDSTATUS") {
    if(!sdReady||SD_MMC.cardType()==CARD_NONE)Serial.println("SDSTATUS NO_SD");
    else Serial.printf("SDSTATUS %s %llu %llu\n",sdBackupActive?"LOCKED":"READY",
                       SD_MMC.cardSize(),SD_MMC.totalBytes());
    return true;
  } else if (line == "SDWALK") {
    if(!sdBackupActive){Serial.println("SDWALK ERR NOT_ACTIVE");return true;}
    sdBackupLastMs=millis();uint32_t files=0,dirs=0;
    if(!walkBackupDir("/",files,dirs,0))Serial.println("SDWALK ERR IO");
    else Serial.printf("SDWALK DONE %lu %lu\n",(unsigned long)files,(unsigned long)dirs);
    sdBackupLastMs=millis();return true;
  } else if (line.startsWith("SDGET ")) {
    if(!sdBackupActive){Serial.println("SDGET ERR NOT_ACTIVE");return true;}
    String path;if(!decodeBackupPath(line.substring(6),path)){Serial.println("SDGET ERR PATH");return true;}
    File f=SD_MMC.open(path,FILE_READ);
    if(!f||f.isDirectory()){if(f)f.close();Serial.println("SDGET ERR OPEN");return true;}
    uint32_t declared=(uint32_t)f.size(),sent=0,crc=0xFFFFFFFFUL;uint8_t buf[1024];
    Serial.printf("SDDATA %lu\n",(unsigned long)declared);Serial.flush();
    bool ok=true;
    while(sent<declared){size_t want=min<size_t>(sizeof(buf),declared-sent);size_t n=f.read(buf,want);
      if(!n||Serial.write(buf,n)!=n){ok=false;break;}crc=crc32Step(crc,buf,n);sent+=n;
      sdBackupLastMs=millis();
    }
    uint32_t finalSize=(uint32_t)f.size();f.close();crc^=0xFFFFFFFFUL;Serial.flush();
    if(ok&&sent==declared&&finalSize==declared)
      Serial.printf("SDDONE %lu %08lX\n",(unsigned long)sent,(unsigned long)crc);
    else Serial.printf("SDFAIL %lu %08lX\n",(unsigned long)sent,(unsigned long)crc);
    sdBackupLastMs=millis();return true;
  } else if (line.startsWith("PUT ")) {
    if(sdBackupActive){Serial.println("ERR BACKUP_LOCKED");return true;}
    int sp = line.lastIndexOf(' ');
    if (sp <= 4) { Serial.println("ERR"); return true; }
    String path = line.substring(4, sp);
    uint32_t size = line.substring(sp + 1).toInt();
    if (!sdReady || size == 0 || size > 4 * 1024 * 1024) {
      Serial.println("ERR");
      return true;
    }
    if (!path.startsWith("/")) path = "/" + path;
    if (!sdPutPathAllowed(path)) {
      Serial.println("ERR");
      return true;
    }
    File f = SD_MMC.open(path, FILE_WRITE);
    if (!f) {
      Serial.println("ERR");
      return true;
    }
    Serial.println("OK");
    static uint8_t buf[2048];
    uint32_t remaining = size;
    Serial.setTimeout(5000);
    while (remaining > 0) {
      size_t want = remaining > sizeof(buf) ? sizeof(buf) : remaining;
      size_t n = Serial.readBytes(buf, want);
      if (n == 0) break;  // timeout
      if (f.write(buf, n) != n) break;
      remaining -= n;
      Serial.println("#");  // ack: listo para el siguiente bloque
    }
    f.close();
    Serial.setTimeout(1000);
    sdDirty = (remaining == 0);
    // A pack file just landed, so which regions are playable may have changed.
    // Flag it rather than rescanning here: this runs between the last data block
    // and the DONE the host is waiting on, and 15 file opens belong nowhere near
    // that. loop() picks it up.
    if (remaining == 0) sdArtDirty = true;
    Serial.println(remaining == 0 ? "DONE" : "ERR");
    return true;
  } else if (line == "LS") {
    File dir = SD_MMC.open("/mons");
    if (dir) {
      File e;
      while ((e = dir.openNextFile())) {
        Serial.printf("%s %u\n", e.name(), (uint32_t)e.size());
        e.close();
      }
      dir.close();
    }
    Serial.println("DONE");
    return true;
  } else if (line == "COLL" || line.startsWith("COLL ")) {
    uint32_t offset = 0;
    unsigned limit = 4;
    if (line.length() > 4) {
      unsigned long parsedOffset = 0;
      int parsed = sscanf(line.c_str() + 5, "%lu %u", &parsedOffset, &limit);
      if (parsed < 1) { Serial.println("ERR"); return true; }
      offset = (uint32_t)parsedOffset;
    }
    if (limit < 1) limit = 1;
    if (limit > 8) limit = 8;
    CollectionRecord page[8];
    uint16_t count = 0; bool more = false;
    CollectionStatus status = collection.list(offset, (uint16_t)limit, page, count, more);
    if (status != COLLECTION_OK) {
      Serial.printf("ERR %s\n", collectionStatusName(status));
      return true;
    }
    for (uint16_t i = 0; i < count; i++) {
      const CollectionRecord &r = page[i];
      Serial.printf("%08lx%08lx %s #%d L%u %s\n",
                    (unsigned long)(r.id >> 32), (unsigned long)r.id,
                    r.origin == COLLECTION_RAISED ? "RAISED" : "CAUGHT",
                    (int)r.mon.dex, (unsigned)r.mon.level,
                    r.mon.nick[0] ? r.mon.nick : "-");
    }
    Serial.printf("PAGE %lu %u %s\n", (unsigned long)offset,
                  (unsigned)count, more ? "MORE" : "END");
    Serial.println("DONE");
    return true;
  }
  return false;
}
