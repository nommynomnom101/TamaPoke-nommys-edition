#include "portrait_pack.h"

static uint32_t crc32Step(uint32_t crc,const uint8_t *data,size_t n) {
  while(n--){crc^=*data++;for(uint8_t b=0;b<8;b++)crc=(crc>>1)^((crc&1)?0xEDB88320UL:0);}
  return crc;
}

static bool fileCrc(File &f,uint32_t &size,uint32_t &crc) {
  size=(uint32_t)f.size();crc=0xFFFFFFFFUL;uint32_t got=0;uint8_t buf[1024];
  while(got<size){size_t want=min<size_t>(sizeof(buf),size-got);size_t n=f.read(buf,want);
    if(!n||n>want)return false;crc=crc32Step(crc,buf,n);got+=n;}
  crc^=0xFFFFFFFFUL;return got==size;
}

// Included by sdmon.cpp. All public commands in this protocol operate on artwork only.
static bool artFilename(const char *name) {
  if (!strcmp(name, "portraits.bin") || !strcmp(name, "thumbs.bin")) return true;
  if (*name == 'p') ++name;
  if (*name == 's') ++name;
  if (strlen(name) != 7 || strcmp(name + 3, ".bin")) return false;
  for (int i = 0; i < 3; ++i) if (name[i] < '0' || name[i] > '9') return false;
  int dex = atoi(name);
  return dex >= 1 && dex <= DEX_COUNT;
}

static bool artCrcText(const char *s) {
  if (strlen(s) != 8) return false;
  for (; *s; ++s) if (!isxdigit((unsigned char)*s)) return false;
  return true;
}

static bool artPresent(const String &p) { return SD_MMC.exists(p.c_str()); }
static bool artRemove(const String &p) {
  return !artPresent(p) || SD_MMC.remove(p.c_str());
}
static bool artMove(const String &a, const String &b) {
  return SD_MMC.rename(a.c_str(), b.c_str());
}

// FAT rename cannot replace a destination. Keep its previous contents across
// either rename. Readers can still access the backup after an interrupted swap.
static File openArt(const String &path) {
  File f = SD_MMC.open(path.c_str(), FILE_READ);
  if (f) return f;
  return SD_MMC.open((path + ".tp-old").c_str(), FILE_READ);
}

static bool validTrainerFile(File &file) {
  if (!file || !file.seek(0)) return false;
  if (file.size()!=668) return TrainerLibrary::scan(file,nullptr);
  PortraitPack legacy;
  legacy.read(file);
  return legacy.valid;
}

static void artReceive(const String &path, uint32_t size, const char *expected, const char *previous) {
  if (sdBackupActive && !artSession) { Serial.println("ERR BACKUP_LOCKED"); return; }
  if (!size || size > 4UL * 1024 * 1024) { Serial.println("ERR SIZE"); return; }
  const bool trainer = path == "/mons/portraits.bin";
  if (trainer && (!expected || !previous || !TrainerLibrary::possible(size))) {
    Serial.println("ERR SIZE"); return;
  }
  const String old = path + ".tp-old", tmp = path + ".tp-new";
  if (artPresent(old)) {
    if (trainer && artPresent(path)) {
      File current = SD_MMC.open(path.c_str(),FILE_READ);
      if (!validTrainerFile(current)) { Serial.println("ERR RECOVERY"); return; }
    }
    bool ok = artPresent(path) ? artRemove(old) : artMove(old, path);
    if (!ok) { Serial.println("ERR RECOVERY"); return; }
  }
  if (previous) {
    bool exists = artPresent(path);
    if (!strcmp(previous,"NEW") ? exists : !exists) { Serial.println("ERR CHANGED"); return; }
    if (exists) {
      File f = openArt(path);
      uint32_t bytes, crc;
      if (!f || !fileCrc(f, bytes, crc) || crc != strtoul(previous,nullptr,16)) {
        Serial.println("ERR CHANGED"); return;
      }
    }
  }
  if (!SD_MMC.exists("/mons") && !SD_MMC.mkdir("/mons")) { Serial.println("ERR WRITE_OPEN"); return; }
  if (!artRemove(tmp)) { Serial.println("ERR READ_ONLY"); return; }
  uint64_t total = SD_MMC.totalBytes(), used = SD_MMC.usedBytes();
  if (used > total || total-used < size) { Serial.println("ERR NO_SPACE"); return; }
  File f = SD_MMC.open(tmp.c_str(), FILE_WRITE);
  if (!f || f.size() != 0) { Serial.println("ERR WRITE_OPEN"); return; }
  Serial.println("OK");
  static uint8_t chunk[2048];
  uint32_t left = size, received = 0xffffffffUL;
  Serial.setTimeout(5000);
  while (left) {
    size_t want = min<size_t>(left,sizeof(chunk));
    if (Serial.readBytes(chunk,want) != want || f.write(chunk,want) != want) break;
    received = crc32Step(received,chunk,want);
    left -= want;
    if (artSession) sdBackupLastMs=millis();
    Serial.println("#");
  }
  Serial.setTimeout(1000);
  f.flush(); f.close();
  received ^= 0xffffffffUL;
  File verify = SD_MMC.open(tmp.c_str(), FILE_READ);
  uint32_t bytes = 0, crc = 0;
  bool valid = !left && (!expected || received == strtoul(expected,nullptr,16)) &&
               verify && fileCrc(verify,bytes,crc) && bytes == size && crc == received;
  if (trainer && valid) valid = validTrainerFile(verify);
  verify.close();
  if (!valid) { artRemove(tmp); Serial.println("ERR INCOMPLETE_OR_CRC"); return; }
  bool replaced = artPresent(path);
  if (replaced && !artMove(path, old)) { Serial.println("ERR REPLACE"); return; }
  if (!artMove(tmp,path)) {
    if (replaced) artMove(old,path);
    Serial.println("ERR COMMIT"); return;
  }
  if (trainer) {
    File installed = SD_MMC.open(path.c_str(),FILE_READ);
    if (!validTrainerFile(installed)) { Serial.println("ERR RECOVERY"); return; }
  }
  if (replaced) artRemove(old);
  sdDirty=true;
  sdArtDirty=true;
  Serial.println("DONE");
}

static bool artCommand(const String &line) {
  if (line == "ARTEND") {
    if (!artSession) { Serial.println("ERR NO_SESSION"); return true; }
    artSession = sdBackupActive = false;
    Serial.println("ARTEND OK"); return true;
  }
  if (line == "ARTBEGIN") {
    if (!sdReady || SD_MMC.cardType() == CARD_NONE) Serial.println("ERR NO_SD");
    else if (sdBackupActive) Serial.println("ERR BACKUP_LOCKED");
    else {
      artSession = sdBackupActive = true;
      sdBackupLastMs = millis();
      Serial.println("ARTBEGIN OK");
    }
    return true;
  }
  if (artSession && (line.startsWith("SD") || line.startsWith("PUT "))) {
    Serial.println("ERR ART_SESSION"); return true;
  }
  const bool legacyPut = line.startsWith("PUT ");
  if (line != "ARTHELLO" && line != "ARTTHUMBS" && !line.startsWith("ARTINFO ") &&
      !line.startsWith("ARTPUT ") && !legacyPut) return false;
  bool mounted = sdReady && SD_MMC.cardType() != CARD_NONE;
  if (line == "ARTHELLO") {
    Serial.printf("TAMAPOKE ART2 %s\n", !mounted ? "NO_SD" : sdBackupActive ? "LOCKED" : "READY");
    return true;
  }
  if (!legacyPut && !artSession) { Serial.println("ERR NO_SESSION"); return true; }
  if (artSession) sdBackupLastMs=millis();
  if (!mounted || (sdBackupActive && !artSession)) {
    Serial.println(!mounted ? "ERR NO_SD" : "ERR BACKUP_LOCKED"); return true;
  }
  if (line == "ARTTHUMBS") {
    File f = openArt("/mons/thumbs.bin");
    if (!f) { Serial.println("MISSING"); return true; }
    uint32_t size, crc;
    if (f.size()>4UL*1024*1024 || !fileCrc(f,size,crc) || !f.seek(0)) {
      Serial.println("ERR THUMBS"); return true;
    }
    Serial.printf("ARTDATA %lu %08lX\n",(unsigned long)size,(unsigned long)crc);
    uint8_t buf[512];
    while(size) {
      size_t n=f.read(buf,min<size_t>(sizeof(buf),size));
      if (!n || Serial.write(buf,n)!=n) return true;
      size-=n;
    }
    Serial.println("DONE"); return true;
  }
  char file[32]={},sizeText[12]={},expected[10]={},previous[10]={},extra=0;
  if (line.startsWith("ARTINFO ")) {
    if (sscanf(line.c_str()+8,"%31s %c",file,&extra)!=1 || !artFilename(file)) {
      Serial.println("ERR PATH"); return true;
    }
    File f=openArt(String("/mons/")+file);
    if (!f) { Serial.println("MISSING"); return true; }
    uint32_t bytes,crc;
    if (!fileCrc(f,bytes,crc)) Serial.println("ERR READ");
    else Serial.printf("ARTFILE %lu %08lX\n",(unsigned long)bytes,(unsigned long)crc);
    return true;
  }
  const char *args=line.c_str()+(legacyPut ? 4 : 7);
  if (*args=='/') ++args;
  if (strncmp(args,"mons/",5)) { Serial.println("ERR PATH"); return true; }
  int n=sscanf(args+5,"%31s %11s %9s %9s %c",file,sizeText,expected,previous,&extra);
  if (!strcmp(file,"portraits.bin") && (legacyPut || strncmp(args,"mons/portraits.bin ",19))) {
    Serial.println("ERR PATH"); return true;
  }
  if (legacyPut && !artFilename(file) && !TAMAPOKE_AUTHORITY_GAMEPLAY) return false; // old tooling outside Hybrid
  if (n!=(legacyPut?2:4) || !artFilename(file) || strlen(sizeText)>7 ||
      strspn(sizeText,"0123456789")!=strlen(sizeText) ||
      (!legacyPut && (!artCrcText(expected) || (strcmp(previous,"NEW") && !artCrcText(previous))))) {
    Serial.println("ERR ARGUMENT"); return true;
  }
  artReceive(String("/mons/")+file,strtoul(sizeText,nullptr,10),
             legacyPut?nullptr:expected,legacyPut?nullptr:previous);
  return true;
}
