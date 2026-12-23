#include "Arduino.h"
#include "Preferences.h"
#include "wild.h"
#include <cstdio>

uint32_t g_seed=41; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
static uint32_t g_ms=0;
uint32_t millis(){return g_ms;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w);if(!ok)bad++;}

int main(){
  WildScheduler first;
  const uint32_t now=1767225600UL;
  ck(first.begin(now),"scheduler initializes a durable deadline");
  uint32_t due=first.nextDue();
  ck(due>=now+WILD_MIN_MINUTES*60UL &&
     due<=now+WILD_MAX_MINUTES*60UL,"deadline is between 20 and 60 minutes");
  ck(!first.due(due-1) && first.due(due),"offer becomes due exactly once its deadline arrives");
  ck(first.consumeOffer(due),"displaying an offer durably schedules the next one");
  uint32_t next=first.nextDue();
  ck(next>due,"the consumed offer cannot immediately repeat");
  WildScheduler rebooted;
  ck(rebooted.begin(due) && rebooted.nextDue()==next && !rebooted.due(due),
     "a reboot retains the next deadline instead of replaying the popup");

  nvs()["wdue"] = std::vector<uint8_t>(4, 0xff);
  WildScheduler corrupt;
  ck(corrupt.begin(now),"a corrupt/far-future deadline is safely replaced");
  ck(corrupt.nextDue()>=now+WILD_MIN_MINUTES*60UL &&
     corrupt.nextDue()<=now+WILD_MAX_MINUTES*60UL,
     "replacement deadline preserves the intended interval");
  WildScheduler badClock;
  ck(!badClock.begin(1),"an implausible RTC is rejected");

  nvs().erase("wdue");
  nvsFaults().failWrites.insert("wdue");
  WildScheduler transient;
  ck(!transient.begin(now),"a transient schedule write failure is reported");
  nvsFaults().failWrites.clear();
  g_ms=WILD_RETRY_MS-1;
  ck(!transient.recover(now,g_ms),"scheduler does not retry rapidly");
  g_ms=WILD_RETRY_MS;
  ck(transient.recover(now,g_ms),"scheduler recovers at the bounded retry");

  ck(wildCaptureChance(100,100)==15,"full-health common capture chance is 15 percent");
  ck(wildCaptureChance(50,100)==40,"half health improves capture chance");
  ck(wildCaptureChance(1,100)>wildCaptureChance(50,100),
     "very low health improves it further");
  ck(wildCaptureChance(0,0)==0,"invalid HP input fails safely");
  const uint8_t hp[] = {100,75,50,25,10,1};
  const uint8_t tiers[] = {R_COMUN,R_EVO,R_RARO,R_LEGENDARIO};
  const uint8_t targets[][6] = {{15,25,40,60,75,84},{7,12,22,38,50,59},
                                {2,4,8,15,25,34},{1,2,3,6,10,15}};
  g_seed = 12345;
  for (int t=0;t<4;++t) for (int h=0;h<6;++h) {
    const auto chance = wildCaptureChance(hp[h],100,tiers[t],IT_POKEBALL);
    ck(chance == targets[t][h],"capture probability matches curve");
    int wins=0;
    for (int trial=0;trial<10000;++trial) wins += random(100) < chance;
    printf("SIM tier=%u hp=%u chance=%u actual=%.2f%%\n",tiers[t],hp[h],chance,wins/100.0);
    ck(abs(wins - chance*100) < 180,"seeded capture rate within 1.8 percentage points");
  }
  ck(wildCaptureChance(0,100,R_COMUN,IT_MASTERBALL)==0,"fainted Pokemon cannot be captured even with Master Ball");
  ck(wildCaptureChance(100,100,R_RARO,IT_ULTRABALL)>wildCaptureChance(100,100,R_RARO,IT_POKEBALL),
     "better ball improves chance");
  ck(wildCaptureChance(50,100,R_COMUN,IT_POKEBALL,AIL_SLEEP)>wildCaptureChance(50,100),
     "status improves chance");
  printf("%s\n",bad?"FAILURES":"all good");
  return bad?1:0;
}
