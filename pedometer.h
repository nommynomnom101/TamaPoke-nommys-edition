#pragma once
#include <stdint.h>

class StepDetector {
public:
  uint8_t sample(uint32_t nowMs, float x, float y, float z);

private:
  float filtered = 1.0f;
  uint32_t peakAt = 0, sampleAt = 0;
  uint8_t cadence = 0;
  bool armed = true;
};

void pedometerBegin();
uint8_t pedometerPoll(uint32_t nowMs);
