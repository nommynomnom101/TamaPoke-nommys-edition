// Run the real audio task/synth against queue, codec and I2S fault boundaries.
#include "Arduino.h"
#include <cassert>
#include <deque>
constexpr int HIGH=1, LOW=0, pdTRUE=1, pdPASS=1;
#define pdMS_TO_TICKS(x) (x)
inline int amplifier=0, polls=0, pollLimit=20;
inline void digitalWrite(int,int value) { amplifier=value; }
struct StopTask {};
using QueueHandle_t=std::deque<uint8_t>*;
inline void (*taskEntry)(void*)=nullptr;
inline QueueHandle_t xQueueCreate(int,int) { return new std::deque<uint8_t>; }
inline void vQueueDelete(QueueHandle_t q) { delete q; }
inline int xQueueSend(QueueHandle_t q,const uint8_t *id,int) { q->push_back(*id); return pdTRUE; }
inline int xQueueReceive(QueueHandle_t q,uint8_t *id,int) {
  if (++polls>pollLimit) throw StopTask{};
  if (q->empty()) return 0;
  *id=q->front();q->pop_front();return pdTRUE;
}
inline int xTaskCreatePinnedToCore(void(*task)(void*),const char*,int,void*,int,void*,int) {
  taskEntry=task;return pdPASS;
}
struct CodecBus {
  void beginTransmission(int) {} void write(int) {}
  int endTransmission(bool=true) { return 0; }
  void requestFrom(int,int) {} bool available() { return true; } int read() { return 0; }
} audioWire;
#define Wire audioWire
#include "../../../../audio.cpp"
#undef Wire
FakeSerial Serial;
static void runTask(int iterations=20) {
  polls=0;pollLimit=iterations;
  try { taskEntry(nullptr); } catch(const StopTask&) {}
}
int main() {
  audioBegin();assert(taskEntry && receivePin==-1);
  runTask();assert(!amplifier && !channelEnabled && stops==1);
  const auto firstWrites=writes;
  sfxPlay(SFX_EAT);runTask();
  assert(writes>firstWrites && starts==1 && stops==2 && !amplifier && !channelEnabled);
  // Reproduce a synth tail with no background music: must render it to
  // completion rather than spinning with PA and core 0 permanently active.
  gSyn.note(0,1000,1,10,-1,4,100);
  runTask();assert(!gSyn.busy() && !amplifier && !channelEnabled);
  audioMusic(MUS_BATTLE);runTask(4);
  assert(amplifier && channelEnabled);
  audioRuntimeIdle(true);runTask();
  assert(!gSyn.busy() && !amplifier && !channelEnabled);
  audioRuntimeIdle(false);runTask(4);assert(amplifier && channelEnabled);
  audioMusic(MUS_NONE);runTask();assert(!amplifier && !channelEnabled);
  puts("PASS actual audio task: complete effects/tails, PA/I2S idle, no RX, music suspend/resume");
}
