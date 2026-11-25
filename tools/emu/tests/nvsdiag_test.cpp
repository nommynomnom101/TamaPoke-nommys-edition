// NVS failures must be visible and, for Party, must never turn a failed load
// into an empty overwrite of data that is still present in flash.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
#include <cstring>

uint32_t g_seed=77; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

static PartyMon mon(int dex) {
  PartyMon m; m.dex=dex; m.level=25; m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; return m;
}

int main(){
  nvs().clear(); nvsFaults().reset();

  // A failed Pet open must not create the init marker or any apparent save.
  nvsFaults().failBegin = true;
  Pet pet;
  pet.begin();
  ck(nvs().empty(), "Pet open failure writes nothing");
  nvsFaults().reset();
  pet.begin();
  ck(nvs().count("init") != 0, "Pet retries initialization after an open failure");

  // A failed init marker must stop the rest of first-save creation, then allow
  // a later explicit begin() to retry cleanly.
  nvs().clear(); nvsFaults().failWrites.insert("init");
  Pet initFail;
  initFail.begin();
  ck(nvs().empty(), "failed init marker is not mistaken for a new save");
  nvsFaults().reset();
  initFail.begin();
  ck(nvs().count("init") != 0, "failed init marker can be retried");

  // Normal scalar/blob/string writes still succeed, including empty strings.
  initFail.nick[0] = 0;
  initFail.trainerName[0] = 0;
  initFail.ageMinutes = 1234;
  initFail.saveNow();
  ck(nvs().count("nick") && nvs()["nick"].size()==1 && nvs()["nick"][0]==0,
     "empty nickname is saved and verified");
  ck(nvs().count("tnam") && nvs()["tnam"].size()==1 && nvs()["tnam"][0]==0,
     "empty trainer name is saved and verified");
  uint32_t savedAge=0; memcpy(&savedAge,nvs()["age"].data(),sizeof(savedAge));
  ck(savedAge==1234, "successful Pet save persists values");
  nvsFaults().failWrites.insert("age");
  initFail.ageMinutes = 5678;
  initFail.saveNow();
  memcpy(&savedAge,nvs()["age"].data(),sizeof(savedAge));
  ck(savedAge==1234, "failed Pet write does not masquerade as persisted");
  nvsFaults().reset();

  // Seed both Party blobs, then make opening fail. Calls to save must not
  // replace either stored blob with the cleared in-memory defaults.
  PartyMon ps[PARTY_SLOTS] = {}; ps[0]=mon(25);
  PartyMon bx[BOX_SLOTS] = {}; bx[0]=mon(133);
  { Preferences seed; seed.begin("tamapoke",false);
    seed.putBytes("party",ps,sizeof(ps)); seed.putBytes("box",bx,sizeof(bx)); }
  auto partyBefore=nvs()["party"], boxBefore=nvs()["box"];
  nvsFaults().failBegin = true;
  Party openFail; openFail.begin(); openFail.save(); openFail.boxSave();
  ck(nvs()["party"]==partyBefore && nvs()["box"]==boxBefore,
     "Party open failure cannot overwrite stored party or box");
  nvsFaults().reset();

  // A key exists and its length is readable, but the blob read fails. This is
  // not the same as a missing key and must block writes for that collection.
  nvsFaults().failReads.insert("party");
  nvsFaults().failReads.insert("box");
  Party readFail; readFail.begin();
  readFail.slots[0]=mon(1); readFail.box[0]=mon(4);
  readFail.save(); readFail.boxSave();
  ck(nvs()["party"]==partyBefore && nvs()["box"]==boxBefore,
     "Party read failure cannot overwrite stored party or box");
  nvsFaults().reset();

  // Missing keys are a legitimate empty save, and exact-length write failures
  // are observable without damaging the previous value.
  nvs().erase("party"); nvs().erase("box");
  Party fresh; fresh.begin(); fresh.slots[0]=mon(6); fresh.box[0]=mon(9);
  fresh.save(); fresh.boxSave();
  ck(nvs().count("party") && nvs().count("box"),
     "legitimately missing Party keys may be created");
  partyBefore=nvs()["party"]; boxBefore=nvs()["box"];
  nvsFaults().failWrites.insert("party"); nvsFaults().failWrites.insert("box");
  fresh.slots[0]=mon(7); fresh.box[0]=mon(10); fresh.save(); fresh.boxSave();
  ck(nvs()["party"]==partyBefore && nvs()["box"]==boxBefore,
     "failed Party writes preserve the previous blobs");
  nvsFaults().reset();
  fresh.save(); fresh.boxSave();
  ck(nvs()["party"]!=partyBefore && nvs()["box"]!=boxBefore,
     "a later ordinary Party save still succeeds");

  printf("%s\n",bad?"FAILURES":"all good");
  return bad?1:0;
}
