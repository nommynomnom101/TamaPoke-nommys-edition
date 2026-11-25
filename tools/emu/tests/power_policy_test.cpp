#include "power_policy.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>
static std::array<uint8_t,256> pmu{}, expander{};
static int failedAddr = -1, failedReg = -1;
static std::vector<unsigned> writes;
static bool read(uint8_t addr, uint8_t reg, uint8_t *out, size_t n) {
  if (addr == failedAddr && (failedReg < 0 || reg == failedReg)) return false;
  auto &memory = addr == 0x34 ? pmu : expander;
  for (size_t i=0;i<n;++i) out[i] = memory[reg+i];
  return true;
}
static bool write(uint8_t addr,uint8_t reg,uint8_t value) {
  if (addr == failedAddr && (failedReg < 0 || reg == failedReg)) return false;
  writes.push_back((addr<<16)|(reg<<8)|value);
  auto &memory = addr == 0x34 ? pmu : expander;
  if (addr == 0x34 && reg == 0x49) memory[reg] &= ~value;
  else memory[reg] = value;
  return true;
}
int main() {
  pmu[3] = 0x4a; pmu[0] = 0x28; pmu[1] = 0x21; pmu[0xa4] = 14;
  pmu[0x34] = 0x0d; pmu[0x35] = 0xe8; // 3560mV
  pmu[0x3a] = 0x10; pmu[0x3b] = 4; // 4100mV
  pmu[0x30] = 0x12; pmu[0x50] = 0xf7;
  expander[3] = 0xa5; expander[1] = 0x77;
  PowerHardware hw{read,write}; assert(hw.begin());
  assert(expander[3] == 0xb5 && expander[1] == 0x77);
  assert(pmu[0x30] == 0x1f && pmu[0x50] == 0xf7);
  for (auto w:writes) assert((w>>16)==0x20 ? ((w>>8)&255)==3 :
    (((w>>8)&255)==0x68 || ((w>>8)&255)==0x30));
  auto s=hw.sample(5000);
  assert(s.battery==1 && s.usb==1 && s.charging==1 && s.percent==14 && s.millivolts==3560 && s.vsys==4100);
  pmu[0xa4]=255; assert(hw.sample(0).percent==-1);
  pmu[0]=0; s=hw.sample(0); assert(s.battery==0 && s.percent==-1 && s.millivolts==-1 && s.usb==0);
  failedAddr=0x34; s=hw.sample(0); assert(s.battery==-1 && s.usb==-1 && s.percent==-1);
  assert(!hw.begin() && hw.sample(0).usb==-1);
  failedAddr=-1; assert(hw.begin());
  failedAddr=0x34; failedReg=0x34; pmu[0]=8;
  assert(hw.sample(0).millivolts==-1); failedAddr=failedReg=-1;
  expander[0]=0x10; assert(hw.buttonLevel()==1);
  expander[2]=0x10; assert(hw.begin()); assert(hw.buttonLevel()==0);
  failedAddr=0x20; assert(hw.buttonLevel()==-1); failedAddr=-1;
  pmu[0x49]=0x9f; assert(hw.shortIrq() && pmu[0x49]==0x97 && !hw.shortIrq());
  // Only P4 and the PMU short-key latch can create key events. Unrelated
  // expander interrupts (P3/P5/P6), including a PMU fault, are not key levels.
  expander[2]=0; assert(hw.begin());
  PowerButton isolated;
  assert(!isolated.update(0,0,false)); assert(!isolated.update(40,0,false));
  for (unsigned now=1000; now<3000; now+=40) {
    expander[0] = (now & 0x80) ? 0xef : 0; // every bit except EXIO4
    pmu[0x49] = 0xf7; // every latch except the short-key bit
    assert(hw.buttonLevel()==0 && !hw.shortIrq());
    assert(!isolated.update(now,hw.buttonLevel(),false));
  }
  pmu[0x49]=8; failedAddr=0x34; failedReg=0x49;
  assert(!hw.shortIrq()); failedAddr=failedReg=-1;
  pmu[0x34]=0xed; pmu[0x35]=0xe8; pmu[0]=8; pmu[0xa4]=60;
  assert(hw.sample(0).millivolts==3560); // reserved high bits masked, H5L8
  pmu[0x34]=pmu[0x35]=0;
  assert(hw.sample(0).millivolts==-1);
  puts("PASS checked telemetry, failed reads, missing battery, invalid SOC, EXIO4 and fault-latch preservation");

  BatteryPolicy policy;
  s={true,1,3500,14,0,0};
  policy.update(s); policy.update(s); assert(policy.level==BatteryLevel::Unknown);
  assert(policy.update(s) && policy.level==BatteryLevel::Low);
  policy.saveAttempted=true;
  s.millivolts=3300;s.percent=4;
  policy.update(s);policy.update(s);policy.update(s);assert(policy.level==BatteryLevel::Critical);
  s.usb=-1;policy.update(s);assert(policy.level==BatteryLevel::Critical && policy.saveAttempted);
  s.usb=1;policy.update(s);assert(policy.level==BatteryLevel::Normal && policy.saveAttempted);
  s.millivolts=3900;s.percent=75;policy.update(s);assert(!policy.saveAttempted);
  s.usb=0;s.battery=0;policy.update(s);assert(policy.level==BatteryLevel::Unknown);
  for (int voltage : {-1,0,2499,4501,8191}) {
    BatteryPolicy invalid;
    s={true,1,voltage,0,0,0};
    for(int i=0;i<6;++i) invalid.update(s);
    assert(invalid.level==BatteryLevel::Unknown && !invalid.saveAttempted);
  }
  puts("PASS low/critical confirmation, hysteresis, USB recovery, no repeated save and unavailable measurements");

  PowerButton key;
  assert(!key.update(100,1,false));assert(!key.update(140,1,false));
  assert(!key.update(1200,0,true));assert(!key.update(1240,0,false));
  assert(!key.update(1250,0,true)); // startup-held release IRQ suppressed
  assert(!key.update(2000,1,false));assert(!key.update(2040,1,false));
  assert(!key.update(2060,0,false));assert(!key.update(2070,1,false));
  assert(!key.update(2100,0,false));assert(key.update(2140,0,true));
  assert(!key.update(2200,0,true)); // same physical press only once
  assert(key.update(3100,0,true)); // latched press during blocking save
  assert(!key.update(4000,1,false));assert(!key.update(4040,1,false));
  assert(!key.update(5300,1,false) && key.longPress);
  assert(!key.update(5400,1,false) && !key.longPress);
  assert(!key.update(5500,0,true));assert(!key.update(5540,0,true));
  PowerButton irqOnly;assert(!irqOnly.update(500,-1,true));assert(irqOnly.update(1100,-1,true));
  puts("PASS debounce, IRQ deduplication, startup-held suppression, blocked-loop latch and long hold");
}
