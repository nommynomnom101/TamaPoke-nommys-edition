#include "authority_config.h"
#include "collection_migration.h"
#include "collection.h"
#include "sdmon.h"
#include <FS.h>
#include <SD_MMC.h>
#include <string.h>

static const char *MIGRATION_DIR = TAMAPOKE_COLLECTION_ROOT "/migration";
static const uint16_t MIGRATION_VERSION = 1;
static const size_t MARKER_BYTES = 32;
static const uint8_t MARKER_PENDING = 1;
static const uint8_t MARKER_COMPLETE = 2;
static const char *HANDOFF_PATH = TAMAPOKE_COLLECTION_ROOT "/migration/handoff.done";
static const char *HANDOFF_NEW = TAMAPOKE_COLLECTION_ROOT "/migration/handoff.new";
static const size_t HANDOFF_BYTES = 16;

struct Marker {
  uint8_t slot = 0;
  uint8_t state = 0;
  uint64_t fingerprint = 0;
  uint64_t id = 0;
};

static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p, uint32_t v) {
  for (uint8_t i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static void put64(uint8_t *p, uint64_t v) {
  for (uint8_t i=0;i<8;i++) p[i]=(uint8_t)(v>>(8*i));
}
static uint16_t get16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1]<<8);
}
static uint32_t get32(const uint8_t *p) {
  uint32_t v=0; for(uint8_t i=0;i<4;i++) v|=(uint32_t)p[i]<<(8*i); return v;
}
static uint64_t get64(const uint8_t *p) {
  uint64_t v=0; for(uint8_t i=0;i<8;i++) v|=(uint64_t)p[i]<<(8*i); return v;
}
static uint32_t crc32(const uint8_t *data, size_t n) {
  uint32_t crc=0xFFFFFFFFu;
  while(n--){ crc^=*data++; for(uint8_t bit=0;bit<8;bit++)
    crc=(crc>>1)^(0xEDB88320u&(uint32_t)-(int32_t)(crc&1)); }
  return ~crc;
}

static CollectionMigrationStatus readHandoffPath(const char *path,bool &exists) {
  exists=SD_MMC.exists(path);if(!exists)return MIGRATION_OK;
  File f=SD_MMC.open(path,FILE_READ);if(!f)return MIGRATION_IO_ERROR;
  if(f.isDirectory()||f.size()!=HANDOFF_BYTES){f.close();return MIGRATION_METADATA_CORRUPT;}
  uint8_t b[HANDOFF_BYTES];size_t got=f.read(b,sizeof(b));f.close();
  if(got!=sizeof(b)||memcmp(b,"TPH1",4))return MIGRATION_METADATA_CORRUPT;
  if(get16(b+4)!=1)return MIGRATION_UNSUPPORTED_VERSION;
  if(get16(b+6)!=HANDOFF_BYTES)return MIGRATION_METADATA_CORRUPT;
  uint32_t stored=get32(b+8);memset(b+8,0,4);
  if (get32(b+12)) return MIGRATION_UNSUPPORTED_VERSION;
  return stored==crc32(b,sizeof(b))?MIGRATION_OK:MIGRATION_METADATA_CORRUPT;
}
static CollectionMigrationStatus readHandoff(bool &exists) {
  return readHandoffPath(HANDOFF_PATH,exists);
}

CollectionMigrationStatus collectionCompleteLegacyHandoff() {
  if(!party.boxLoadConfirmed()||party.boxCount()!=0)return MIGRATION_NVS_NOT_READY;
  if(!sdReady||collection.status()!=COLLECTION_OK)return MIGRATION_SD_NOT_READY;
  if(!SD_MMC.exists(MIGRATION_DIR)&&!SD_MMC.mkdir(MIGRATION_DIR))return MIGRATION_IO_ERROR;
  bool exists=false;CollectionMigrationStatus s=readHandoff(exists);
  if(s!=MIGRATION_OK||exists)return s;
  uint8_t b[HANDOFF_BYTES]={0};memcpy(b,"TPH1",4);put16(b+4,1);put16(b+6,HANDOFF_BYTES);put32(b+8,crc32(b,sizeof(b)));
  if(SD_MMC.exists(HANDOFF_NEW)&&!SD_MMC.remove(HANDOFF_NEW))return MIGRATION_IO_ERROR;
  File f=SD_MMC.open(HANDOFF_NEW,FILE_WRITE);if(!f)return MIGRATION_IO_ERROR;
  size_t wrote=f.write(b,sizeof(b));f.flush();f.close();
  if(wrote!=sizeof(b)){SD_MMC.remove(HANDOFF_NEW);return MIGRATION_IO_ERROR;}
  bool candidate=false;s=readHandoffPath(HANDOFF_NEW,candidate);
  if(s!=MIGRATION_OK||!candidate){SD_MMC.remove(HANDOFF_NEW);return MIGRATION_IO_ERROR;}
  if(!SD_MMC.rename(HANDOFF_NEW,HANDOFF_PATH))return MIGRATION_IO_ERROR;
  s=readHandoff(exists);return s==MIGRATION_OK&&exists?MIGRATION_OK:MIGRATION_IO_ERROR;
}

static void markerPath(char *out, size_t n, uint8_t slot, const char *suffix) {
  snprintf(out,n,TAMAPOKE_COLLECTION_ROOT "/migration/box%02u%s",(unsigned)slot,suffix);
}

static void encodeMarker(const Marker &m, uint8_t out[MARKER_BYTES]) {
  memset(out,0,MARKER_BYTES);
  memcpy(out,"TPM1",4); put16(out+4,MIGRATION_VERSION); put16(out+6,MARKER_BYTES);
  out[12]=m.slot; out[13]=m.state; put64(out+16,m.fingerprint); put64(out+24,m.id);
  put32(out+8,crc32(out,MARKER_BYTES));
}

static CollectionMigrationStatus decodeMarker(const uint8_t *data, size_t n,
                                               uint8_t expectedSlot, Marker &m) {
  if (!data || n<6 || memcmp(data,"TPM1",4)) return MIGRATION_METADATA_CORRUPT;
  if (get16(data+4)!=MIGRATION_VERSION) return MIGRATION_UNSUPPORTED_VERSION;
  if (n!=MARKER_BYTES || get16(data+6)!=MARKER_BYTES) return MIGRATION_METADATA_CORRUPT;
  uint8_t checked[MARKER_BYTES]; memcpy(checked,data,n);
  uint32_t stored=get32(checked+8); memset(checked+8,0,4);
  if (stored!=crc32(checked,n)) return MIGRATION_METADATA_CORRUPT;
  m.slot=data[12]; m.state=data[13]; m.fingerprint=get64(data+16); m.id=get64(data+24);
  if (m.slot!=expectedSlot || (m.state!=MARKER_PENDING && m.state!=MARKER_COMPLETE) ||
      data[14] || data[15] || !m.fingerprint || !m.id) return MIGRATION_METADATA_CORRUPT;
  return MIGRATION_OK;
}

static CollectionMigrationStatus readMarkerPath(const char *path, uint8_t slot, Marker &m,
                                                bool &exists) {
  exists=SD_MMC.exists(path);
  if(!exists) return MIGRATION_OK;
  File f=SD_MMC.open(path,FILE_READ);
  if(!f) return MIGRATION_IO_ERROR;
  if(f.isDirectory() || f.size()<6){f.close();return MIGRATION_METADATA_CORRUPT;}
  uint8_t prefix[6]; size_t prefixN=f.read(prefix,sizeof(prefix));
  if(prefixN!=sizeof(prefix)){f.close();return MIGRATION_IO_ERROR;}
  if(memcmp(prefix,"TPM1",4)){f.close();return MIGRATION_METADATA_CORRUPT;}
  if(get16(prefix+4)!=MIGRATION_VERSION){f.close();return MIGRATION_UNSUPPORTED_VERSION;}
  if(f.size()!=MARKER_BYTES || !f.seek(0)){f.close();return MIGRATION_METADATA_CORRUPT;}
  uint8_t bytes[MARKER_BYTES]; size_t got=f.read(bytes,sizeof(bytes)); f.close();
  if(got!=sizeof(bytes)) return MIGRATION_IO_ERROR;
  return decodeMarker(bytes,sizeof(bytes),slot,m);
}

CollectionStatus collectionInspectMigrationEntry(const char *name) {
  if (!strcmp(name, ".") || !strcmp(name, "..")) return COLLECTION_OK;
  if (!strcmp(name, "handoff.new")) return COLLECTION_UNHEALTHY;
  bool exists = false;
  CollectionMigrationStatus status;
  if (!strcmp(name, "handoff.done")) {
    status = readHandoff(exists);
  } else {
    if (strlen(name) != 9 || strncmp(name, "box", 3) ||
        name[3] < '0' || name[3] > '9' || name[4] < '0' || name[4] > '9')
      return COLLECTION_CORRUPT;
    const unsigned slot = (name[3] - '0') * 10 + name[4] - '0';
    if (slot >= BOX_SLOTS) return COLLECTION_CORRUPT;
    const char *suffix = name + 5;
    if (!strcmp(suffix, ".new") || !strcmp(suffix, ".bak")) return COLLECTION_UNHEALTHY;
    if (strcmp(suffix, ".mig")) return COLLECTION_CORRUPT;
    char path[56];
    markerPath(path, sizeof(path), slot, suffix);
    Marker marker;
    status = readMarkerPath(path, slot, marker, exists);
    if (status == MIGRATION_OK && exists && marker.state == MARKER_PENDING)
      return COLLECTION_UNHEALTHY;
  }
  if (status == MIGRATION_UNSUPPORTED_VERSION) return COLLECTION_UNSUPPORTED_VERSION;
  if (status == MIGRATION_METADATA_CORRUPT) return COLLECTION_CORRUPT;
  return status == MIGRATION_OK && exists ? COLLECTION_OK : COLLECTION_IO_ERROR;
}

static CollectionMigrationStatus recoverMarker(uint8_t slot) {
  char live[56],fresh[56],backup[56];
  markerPath(live,sizeof(live),slot,".mig"); markerPath(fresh,sizeof(fresh),slot,".new");
  markerPath(backup,sizeof(backup),slot,".bak");
  Marker m; bool liveExists=false;
  CollectionMigrationStatus liveStatus=readMarkerPath(live,slot,m,liveExists);
  if(liveExists && liveStatus==MIGRATION_OK){
    if(SD_MMC.exists(fresh)&&!SD_MMC.remove(fresh)) return MIGRATION_IO_ERROR;
    if(SD_MMC.exists(backup)&&!SD_MMC.remove(backup)) return MIGRATION_IO_ERROR;
    return MIGRATION_OK;
  }
  if(liveExists && liveStatus==MIGRATION_UNSUPPORTED_VERSION) return liveStatus;
  Marker old; bool backupExists=false;
  CollectionMigrationStatus backupStatus=readMarkerPath(backup,slot,old,backupExists);
  if(backupExists){
    if(backupStatus!=MIGRATION_OK) return backupStatus;
    if(liveExists&&!SD_MMC.remove(live)) return MIGRATION_IO_ERROR;
    if(!SD_MMC.rename(backup,live)) return MIGRATION_IO_ERROR;
    Marker check; bool checkExists=false;
    if(readMarkerPath(live,slot,check,checkExists)!=MIGRATION_OK||!checkExists)
      return MIGRATION_IO_ERROR;
    if(SD_MMC.exists(fresh)) SD_MMC.remove(fresh);
    return MIGRATION_OK;
  }
  if(liveExists) return liveStatus;
  // A candidate without a prior marker was never committed.
  if(SD_MMC.exists(fresh)&&!SD_MMC.remove(fresh)) return MIGRATION_IO_ERROR;
  return MIGRATION_OK;
}

static CollectionMigrationStatus writeMarker(const Marker &m) {
  char live[56],fresh[56],backup[56];
  markerPath(live,sizeof(live),m.slot,".mig"); markerPath(fresh,sizeof(fresh),m.slot,".new");
  markerPath(backup,sizeof(backup),m.slot,".bak");
  uint8_t bytes[MARKER_BYTES]; encodeMarker(m,bytes);
  if(SD_MMC.exists(fresh)&&!SD_MMC.remove(fresh)) return MIGRATION_IO_ERROR;
  File f=SD_MMC.open(fresh,FILE_WRITE);
  if(!f) return MIGRATION_IO_ERROR;
  size_t wrote=f.write(bytes,sizeof(bytes)); f.flush(); f.close();
  if(wrote!=sizeof(bytes)) { SD_MMC.remove(fresh); return MIGRATION_IO_ERROR; }
  Marker check; bool exists=false;
  if(readMarkerPath(fresh,m.slot,check,exists)!=MIGRATION_OK||!exists){
    SD_MMC.remove(fresh); return MIGRATION_IO_ERROR;
  }
  bool hadLive=SD_MMC.exists(live);
  if(hadLive){
    if(SD_MMC.exists(backup)&&!SD_MMC.remove(backup)) return MIGRATION_IO_ERROR;
    if(!SD_MMC.rename(live,backup)){SD_MMC.remove(fresh);return MIGRATION_IO_ERROR;}
  }
  if(!SD_MMC.rename(fresh,live)||readMarkerPath(live,m.slot,check,exists)!=MIGRATION_OK||!exists){
    if(SD_MMC.exists(live)) SD_MMC.remove(live);
    if(hadLive) SD_MMC.rename(backup,live);
    return MIGRATION_IO_ERROR;
  }
  if(hadLive&&!SD_MMC.remove(backup))
    Serial.println("MIGRATION ERROR: metadata backup cleanup failed");
  return MIGRATION_OK;
}

static bool recordsMatch(uint64_t id, const PartyMon &mon, CollectionStatus &status) {
  CollectionRecord existing;
  status=collection.read(id,existing);
  if(status!=COLLECTION_OK) return false;
  CollectionRecord wanted; wanted.id=id; wanted.origin=COLLECTION_RAISED; wanted.mon=mon;
  uint8_t a[COLLECTION_RECORD_BYTES],b[COLLECTION_RECORD_BYTES];
  if(collectionEncode(existing,a)!=COLLECTION_OK||collectionEncode(wanted,b)!=COLLECTION_OK){
    status=COLLECTION_CORRUPT; return false;
  }
  if (memcmp(a,b,sizeof(a))) return false;
  // Decoders may normalize legacy text. Prove the actual stored encoding too,
  // including its CRC, so normalization cannot hide different historical bytes.
  char path[48];
  snprintf(path,sizeof(path),TAMAPOKE_COLLECTION_ROOT "/%016llx.pkm",(unsigned long long)id);
  File file=SD_MMC.open(path,FILE_READ);
  if (!file) { status=COLLECTION_IO_ERROR;return false; }
  uint8_t raw[COLLECTION_RECORD_BYTES];
  const bool exact=!file.isDirectory() && file.size()==sizeof(raw) &&
    file.read(raw,sizeof(raw))==sizeof(raw) && !memcmp(raw,b,sizeof(raw));
  file.close();
  if (!exact) status=COLLECTION_CORRUPT;
  return exact;
}

static CollectionMigrationStatus mapCollection(CollectionStatus s) {
  if(s==COLLECTION_UNSUPPORTED_VERSION) return MIGRATION_UNSUPPORTED_VERSION;
  if(s==COLLECTION_CORRUPT||s==COLLECTION_EXISTS||s==COLLECTION_UNHEALTHY)
    return MIGRATION_RECORD_MISMATCH;
  if(s==COLLECTION_NOT_MOUNTED||s==COLLECTION_READ_ONLY||s==COLLECTION_FULL)
    return MIGRATION_SD_NOT_READY;
  return MIGRATION_IO_ERROR;
}

static bool validSource(const PartyMon &mon, uint64_t id) {
  CollectionRecord r; r.id=id; r.origin=COLLECTION_RAISED; r.mon=mon;
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  return collectionEncode(r,bytes)==COLLECTION_OK;
}

const char *collectionVerifyLegacyBox(const PartyMon (&box)[BOX_SLOTS]) {
  if (!sdReady || collection.status()!=COLLECTION_OK) return "box: SD unavailable";
  bool handoff=false;
  const auto hs=readHandoff(handoff);
  if (hs==MIGRATION_UNSUPPORTED_VERSION) return "box: handoff version";
  if (hs!=MIGRATION_OK) return "box: corrupt handoff";
  if (!handoff) return "box: handoff required";
  if (SD_MMC.exists(HANDOFF_NEW)) return "box: incomplete handoff";
  for (uint8_t slot=0;slot<BOX_SLOTS;++slot) {
    char path[56];
    for (const char *suffix : {".new", ".bak"}) {
      markerPath(path,sizeof(path),slot,suffix);
      if (SD_MMC.exists(path)) return "box: incomplete marker";
    }
    markerPath(path,sizeof(path),slot,".mig");
    Marker marker; bool marked=false;
    const auto status=readMarkerPath(path,slot,marker,marked);
    if (status==MIGRATION_UNSUPPORTED_VERSION) return "box: marker version";
    if (status!=MIGRATION_OK) return "box: corrupt marker";
    const auto &mon=box[slot];
    if (!mon.dex) {
      if (marked) return "box: source changed";
      continue;
    }
    const auto fingerprint=collectionLegacyFingerprint(mon);
    const auto id=collectionLegacyId(slot,fingerprint);
    if (!validSource(mon,id)) return "box: invalid source";
    if (!marked || marker.state!=MARKER_COMPLETE) return "box: migration incomplete";
    if (marker.fingerprint!=fingerprint || marker.id!=id) return "box: source changed";
    CollectionStatus recordStatus;
    if (!recordsMatch(id,mon,recordStatus) && recordStatus!=COLLECTION_NOT_FOUND)
      return recordStatus==COLLECTION_UNSUPPORTED_VERSION ? "box: record version" : "box: record mismatch";
    // TPH1 authorizes withdrawal/release after verified migration. Absence is
    // intentional ownership evidence, never permission to replay the old Box.
    // Present records must still be exact CRC-checked v1 Raised encodings.
  }
  return nullptr;
}

CollectionMigrationResult collectionMigrateLegacyBox() {
  CollectionMigrationResult result;
  if(!party.boxLoadConfirmed()){result.status=MIGRATION_NVS_NOT_READY;return result;}
  if(!sdReady||collection.status()!=COLLECTION_OK){result.status=MIGRATION_SD_NOT_READY;return result;}
  if(!SD_MMC.exists(MIGRATION_DIR)&&!SD_MMC.mkdir(MIGRATION_DIR)){
    result.status=MIGRATION_IO_ERROR;return result;
  }
  bool handoff=false;
  result.status=readHandoff(handoff);
  if(result.status!=MIGRATION_OK||handoff)return result;

  // Preflight every source and marker before creating any record. A changed
  // slot or damaged marker stops the whole pass, preserving both sides.
  for(uint8_t slot=0;slot<BOX_SLOTS;slot++){
    CollectionMigrationStatus rs=recoverMarker(slot);
    if(rs!=MIGRATION_OK){result.status=rs;result.failedSlot=slot;return result;}
    char live[56]; markerPath(live,sizeof(live),slot,".mig");
    Marker marker; bool marked=false;
    rs=readMarkerPath(live,slot,marker,marked);
    if(rs!=MIGRATION_OK){result.status=rs;result.failedSlot=slot;return result;}
    const PartyMon &mon=party.box[slot];
    if(mon.empty()){
      if(marked){result.status=MIGRATION_SOURCE_CHANGED;result.failedSlot=slot;return result;}
      continue;
    }
    uint64_t fingerprint=collectionLegacyFingerprint(mon);
    uint64_t id=collectionLegacyId(slot,fingerprint);
    if(!validSource(mon,id)){result.status=MIGRATION_RECORD_MISMATCH;result.failedSlot=slot;return result;}
    if(marked&&(marker.fingerprint!=fingerprint||marker.id!=id)){
      result.status=MIGRATION_SOURCE_CHANGED;result.failedSlot=slot;return result;
    }
    CollectionStatus recordStatus;
    bool same=recordsMatch(id,mon,recordStatus);
    if(marked&&marker.state==MARKER_COMPLETE&&!same){
      result.status=recordStatus==COLLECTION_NOT_FOUND?MIGRATION_RECORD_MISMATCH:mapCollection(recordStatus);
      result.failedSlot=slot;return result;
    }
    if(!same&&recordStatus!=COLLECTION_NOT_FOUND){
      result.status=mapCollection(recordStatus);result.failedSlot=slot;return result;
    }
  }

  for(uint8_t slot=0;slot<BOX_SLOTS;slot++){
    const PartyMon snapshot=party.box[slot];
    if(snapshot.empty()) continue;
    uint64_t fingerprint=collectionLegacyFingerprint(snapshot);
    uint64_t id=collectionLegacyId(slot,fingerprint);
    char live[56]; markerPath(live,sizeof(live),slot,".mig");
    Marker marker; bool marked=false;
    CollectionMigrationStatus rs=readMarkerPath(live,slot,marker,marked);
    if(rs!=MIGRATION_OK){result.status=rs;result.failedSlot=slot;return result;}
    if(marked&&marker.state==MARKER_COMPLETE){result.alreadyPresent++;continue;}
    if(!marked){
      marker.slot=slot;marker.state=MARKER_PENDING;marker.fingerprint=fingerprint;marker.id=id;
      rs=writeMarker(marker);
      if(rs!=MIGRATION_OK){result.status=rs;result.failedSlot=slot;return result;}
    }
    if(collectionLegacyFingerprint(party.box[slot])!=fingerprint){
      result.status=MIGRATION_SOURCE_CHANGED;result.failedSlot=slot;return result;
    }
    bool created=false;
    CollectionStatus cs=collection.ensure(id,COLLECTION_RAISED,snapshot,created);
    if(cs!=COLLECTION_OK){result.status=mapCollection(cs);result.failedSlot=slot;return result;}
    CollectionStatus verifyStatus;
    if(!recordsMatch(id,snapshot,verifyStatus)){
      result.status=mapCollection(verifyStatus);result.failedSlot=slot;return result;
    }
    if(collectionLegacyFingerprint(party.box[slot])!=fingerprint){
      result.status=MIGRATION_SOURCE_CHANGED;result.failedSlot=slot;return result;
    }
    marker.state=MARKER_COMPLETE;
    rs=writeMarker(marker);
    if(rs!=MIGRATION_OK){result.status=rs;result.failedSlot=slot;return result;}
    if(created) result.migrated++; else result.alreadyPresent++;
  }
  if(result.migrated)
    Serial.printf("COLLECTION migration: %u added, %u already present\n",
                  result.migrated,result.alreadyPresent);
  return result;
}
