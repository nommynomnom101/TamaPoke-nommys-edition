// The SD transport needs the ESP32 filesystem, but the record format is pure
// and testable on the host: exact field round-trip plus every validation guard.
#include "Arduino.h"
#include "Preferences.h"
#include "collection.h"
#include "collection_migration.h"
#include "sdmon.h"
#include "moves.h"
#include <cstdio>
#include <cstring>

uint32_t g_seed=71; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w);if(!ok)bad++;}

static CollectionRecord sample() {
  CollectionRecord r;
  r.id=0x0123456789ABCDEFULL; r.origin=COLLECTION_CAUGHT;
  r.mon.dex=133; r.mon.level=73; r.mon.medals=456; r.mon.shiny=1;
  r.mon.ivAtk=31; r.mon.ivDef=22; r.mon.ivSpe=17; r.mon.ivHp=9;
  r.mon.trAtk=88; r.mon.trDef=77; r.mon.trSpe=66;
  snprintf(r.mon.nick,sizeof(r.mon.nick),"SPARK");
  r.mon.moves[0]=MV_TACKLE; r.mon.moves[1]=MV_DOUBLE_EDGE;
  r.mon.moves[2]=MV_SWIFT; r.mon.moves[3]=MV_BITE;
  return r;
}

int main(){
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  CollectionRecord in=sample(), out;
  ck(collectionEncode(in,bytes)==COLLECTION_OK,"a valid record encodes");
  ck(collectionDecode(bytes,sizeof(bytes),out)==COLLECTION_OK,"a valid record decodes");
  ck(out.id==in.id && out.origin==in.origin && out.mon.dex==in.mon.dex &&
     out.mon.level==in.mon.level && out.mon.medals==in.mon.medals,
     "identity, origin, species, level, and medals round-trip");
  ck(out.mon.ivAtk==31 && out.mon.trDef==77 && out.mon.shiny==1 &&
     !strcmp(out.mon.nick,"SPARK") && out.mon.moves[3]==MV_BITE,
     "IVs, training, shiny, nickname, and moves round-trip");

  uint8_t corrupt[COLLECTION_RECORD_BYTES]; memcpy(corrupt,bytes,sizeof(corrupt));
  corrupt[40]^=0x80;
  ck(collectionDecode(corrupt,sizeof(corrupt),out)==COLLECTION_CORRUPT,
     "checksum rejects payload corruption");
  memcpy(corrupt,bytes,sizeof(corrupt)); corrupt[4]++;
  ck(collectionDecode(corrupt,sizeof(corrupt),out)==COLLECTION_UNSUPPORTED_VERSION,
     "an unknown version is explicit, not misread");
  ck(collectionDecode(bytes,sizeof(bytes)-1,out)==COLLECTION_CORRUPT,
     "a truncated record is rejected");
  in.id=0;
  ck(collectionEncode(in,bytes)==COLLECTION_INVALID_ARGUMENT,"zero IDs cannot be stored");
  in=sample(); in.mon.moves[0]=MOVE_COUNT;
  ck(collectionEncode(in,bytes)==COLLECTION_INVALID_ARGUMENT,"invalid move indices cannot be stored");
  in=sample(); in.mon.dex=0;
  ck(collectionEncode(in,bytes)==COLLECTION_INVALID_ARGUMENT,"empty party slots cannot become records");

  PartyMon legacy=sample().mon;
  uint64_t fp=collectionLegacyFingerprint(legacy);
  ck(fp==collectionLegacyFingerprint(legacy),"legacy fingerprints are deterministic");
  ck(collectionLegacyId(3,fp)==collectionLegacyId(3,fp),"migration IDs survive a reset");
  ck(collectionLegacyId(3,fp)!=collectionLegacyId(4,fp),"identical mons in different slots stay distinct");
  legacy.level++;
  ck(collectionLegacyFingerprint(legacy)!=fp,"a changed source slot is detectable");

  ck(sdPutPathAllowed(String("/mons/p025.bin")),"legacy PUT still accepts sprite files");
  ck(!sdPutPathAllowed(String("/collection/record.pkm")),"PUT cannot target collection records");
  ck(!sdPutPathAllowed(String("/mons/../collection/record.pkm")),"PUT rejects path traversal");
  ck(!sdPutPathAllowed(String("/mons/..")),"PUT rejects a parent-directory target");
  ck(!sdPutPathAllowed(String("/mons/subdir/file.bin")),"PUT rejects nested paths");
  printf("%s\n",bad?"FAILURES":"all good");
  return bad?1:0;
}
