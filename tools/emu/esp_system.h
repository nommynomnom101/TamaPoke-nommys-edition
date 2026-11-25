#pragma once
#include <cstdint>
#include "Arduino.h"

inline uint32_t esp_random() {
  g_seed = g_seed * 1664525u + 1013904223u;
  return g_seed;
}
