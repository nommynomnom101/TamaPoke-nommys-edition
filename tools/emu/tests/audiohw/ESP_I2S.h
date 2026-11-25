#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
using i2s_chan_handle_t = int;
constexpr int ESP_OK=0, I2S_MODE_STD=0, I2S_DATA_BIT_WIDTH_16BIT=0;
constexpr int I2S_SLOT_MODE_STEREO=0, I2S_STD_SLOT_BOTH=0;
inline bool channelEnabled=true;
inline unsigned stops=0, starts=0, writes=0;
inline int receivePin=99;
inline int i2s_channel_disable(int) { assert(channelEnabled); channelEnabled=false; ++stops; return ESP_OK; }
inline int i2s_channel_enable(int) { assert(!channelEnabled); channelEnabled=true; ++starts; return ESP_OK; }
class I2SClass {
public:
  void setPins(int,int,int,int rx,int) { receivePin=rx; }
  bool begin(int,int,int,int,int) { channelEnabled=true; return true; }
  void end() { channelEnabled=false; }
  int txChan() { return 1; }
  size_t write(const uint8_t *,size_t n) { assert(channelEnabled); ++writes; return n; }
};
