#pragma once
#include "items.h"

// Rows contain stable references only. Collection remains the sole owner.
constexpr uint8_t FARM_PLOTS = 6, FARM_TYPES = 3;
struct BerryCrop {
  const char *name;
  uint16_t seconds;
  uint8_t price;
};
inline constexpr BerryCrop BERRIES[FARM_TYPES] = {
  {"CHERI",  15 * 60,  6},
  {"ORAN",   45 * 60, 15},
  {"LUM",   120 * 60, 35},
};

struct FarmPlot {
  uint64_t worker = 0;
  uint16_t remaining = 0;
  uint8_t crop = 0;  // 0 = empty, 1..3 = red, blue, green
  bool ready() const { return crop && !remaining; }
  uint8_t stage() const {
    if (!crop) return 0;
    const auto total = BERRIES[crop - 1].seconds;
    return 1 + (total - remaining) * 4 / total;
  }
};

struct FarmState {
  FarmPlot plots[FARM_PLOTS];
  uint8_t stock[FARM_TYPES] = {};
  bool started = false;

  void advance(uint32_t seconds) {
    for (auto &p : plots)
      p.remaining = seconds >= p.remaining ? 0 : p.remaining - seconds;
  }
  bool valid() const {
    for (auto count : stock) if (count > BAG_STACK_MAX || (count && !started)) return false;
    for (unsigned i = 0; i < FARM_PLOTS; ++i) {
      const auto &p = plots[i];
      if (p.crop > FARM_TYPES || (!started && (p.crop || p.worker)) ||
          p.remaining > (p.crop ? BERRIES[p.crop - 1].seconds : 0)) return false;
      for (unsigned j = 0; j < i; ++j)
        if (p.worker && p.worker == plots[j].worker) return false;
    }
    return true;
  }
};

enum class FarmAction : uint8_t { Plant, Harvest, Assign, Feed, Sell, Move };
enum class FarmResult : uint8_t { Ok, Invalid, Busy, Missing, Full, Storage, Asleep };
