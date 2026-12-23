#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>

uint32_t g_seed=97; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w);if(!ok)bad++;}

static void levelTo(Pet &p,uint8_t level){
  p.ageMinutes=(uint32_t)(level-1)*MINUTES_PER_LEVEL;
  p.battleExp=0;
}

int main(){
  Pet p; p.begin(); p.dbgHatchAs(6,false);
  p.ivAtk=p.ivDef=p.ivSpe=31;
  p.liveOrigin=1;

  const uint8_t gates[5]={20,40,60,80,95};
  const uint8_t completed[5]={20,40,60,80,90};
  for(uint8_t rank=0;rank<5;rank++){
    p.trAtk=p.trDef=p.trSpe=completed[rank];
    levelTo(p,gates[rank]-1);
    ck(p.trainingPrestige()==rank,"a completed stage remains level-locked");
    levelTo(p,gates[rank]);
    ck(p.trainingPrestige()==rank+1,"the next prestige unlocks at its level gate");
  }
  ck(p.trainingCapPercent()==100 && p.trainingCapAtk()==100,
     "Prestige 5 restores the original IV-dependent maximum");

  const uint8_t caps[6]={20,40,60,80,90,100};
  for (uint8_t rank=0;rank<6;++rank) {
    const uint8_t level = rank < 5 ? gates[rank]-1 : 100;
    levelTo(p,level);
    for (uint8_t iv : {uint8_t(8),uint8_t(20),uint8_t(31)}) {
      p.ivAtk=p.ivDef=p.ivSpe=iv;
      const uint8_t cap=Pet::trMaxFor(iv)*caps[rank]/100;
      for (int offset : {-1,0,1}) {
        p.trAtk=p.trDef=p.trSpe=cap+offset;
        ck(p.trainingPrestige()==rank && p.trainingCapAtk()==cap,
           "rank and IV cap stable immediately below, at and above unlocked cap");
        const auto before=p.trAtk;
        const auto added=p.rewardTrainingStat(10,0);
        ck(added==(offset<0?1:0) && p.trAtk==(offset<0?cap:before),
           "training stops at cap and retains existing excess");
      }
    }
  }
  p.ivAtk=p.ivDef=p.ivSpe=31;
  for (uint8_t level : {uint8_t(99),uint8_t(100)}) {
    levelTo(p,level); p.trAtk=p.trDef=p.trSpe=99;
    ck(p.trainingPrestige()==5 && p.rewardTrainingStat(10,0)==1 &&
       p.trAtk==100 && p.rewardTrainingStat(10,0)==0,
       "level 99 and 100 can complete Prestige 5 exactly");
  }
  p.trAtk=p.trDef=p.trSpe=20; levelTo(p,20);
  p.trSpe=19;
  ck(p.trainingPrestige()==0,"all three stats must complete the prior stage");
  p.trSpe=20;
  ck(p.trainingPrestige()==1,"completing the last stat unlocks the stage");

  levelTo(p,19); p.battleExp=BATTLE_EXP_PER_LEVEL;
  ck(p.level()==20 && p.trainingPrestige()==1,
     "battle EXP contributes to the effective prestige level gate");

  p.liveOrigin=2; p.trAtk=p.trDef=p.trSpe=90; levelTo(p,100);
  ck(p.trainingPrestige()==0 && p.trainingCapPercent()==20,
     "Caught Pokemon cannot prestige");
  uint8_t before=p.trAtk, beforeDef=p.trDef, beforeSpe=p.trSpe;
  p.trainStrength(255);
  p.trainSpeed(255);
  p.playResult(40);
  ck(p.trAtk==before && p.trDef==beforeDef && p.trSpe==beforeSpe,
     "existing Caught values above the lock are preserved by every trainer");

  p.liveOrigin=1; levelTo(p,1); p.trAtk=p.trDef=p.trSpe=20;
  uint8_t which=9;
  ck(p.rewardTraining(8,which)==0,"gym rewards cannot bypass a locked stage");
  p.trSpe=19;
  ck(p.rewardTraining(8,which)==1 && which==2 && p.trSpe==20,
     "a reward uses the only eligible stat and stops at the stage cap");

  levelTo(p,1); p.liveOrigin=1; p.trAtk=75; p.trDef=74; p.trSpe=73;
  p.saveNow();
  Pet reload; reload.begin();
  ck(reload.trAtk==75 && reload.trDef==74 && reload.trSpe==73,
     "existing high training survives save and reload without reduction");

  PartyMon m; m.dex=6; m.level=50; m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=31;
  m.trAtk=55; m.trDef=54; m.trSpe=53;
  PartyIdentity id; id.id=0x55667788ULL; id.origin=2;
  id.fingerprint=partyMonFingerprint(m);
  Pet revived; revived.begin();
  ck(revived.reviveFrom(m,id) && revived.liveOrigin==2 &&
     revived.trAtk==55 && revived.trDef==54 && revived.trSpe==53 &&
     revived.trainingCapPercent()==20,
     "revival preserves Caught origin and training without unlocking prestige");

  printf("%s\n",bad?"FAILURES":"all good");
  return bad?1:0;
}
