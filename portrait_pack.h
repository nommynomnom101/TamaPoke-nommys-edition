#pragma once
#include <stdint.h>
#include "trainer_library.h"
#include <string.h>

// TPA1: magic, count, width, height, colors, LE CRC32(payload).
// Eight records: 12-byte terminated label, three LE RGB565 colors,
// then 64 row-major packed bytes, low pair first. Index 3 is transparent.
struct PortraitPack {
  static constexpr unsigned stride = 82;
  uint8_t bytes[12 + 8 * stride] = {};
  bool valid = false;

  template<class F> void read(F &&file) {
    valid = false;
    if (file && !file.isDirectory() && file.size() == sizeof(bytes) &&
        file.read(bytes, sizeof(bytes)) == sizeof(bytes)) validate();
  }

  void validate() {
    valid = false;
    if (memcmp(bytes, "TPA1", 4) || bytes[4] != 8 || bytes[5] != 16 ||
        bytes[6] != 16 || bytes[7] != 3) return;
    uint32_t crc = 0xffffffffu;
    for (unsigned i = 12; i < sizeof(bytes); ++i) {
      crc ^= bytes[i];
      for (int j = 0; j < 8; ++j)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    crc = ~crc;
    for (int j = 0; j < 4; ++j)
      if (bytes[8+j] != uint8_t(crc >> (8*j))) return;
    for (unsigned i = 0; i < 8; ++i) {
      const uint8_t *p = record(i);
      if (!p[0] || p[11]) return;
      for (int j = 0; j < 11 && p[j]; ++j)
        if (p[j] < 32 || p[j] > 126) return;
    }
    valid = true;
  }

  const uint8_t *record(unsigned slot) const { return bytes + 12 + (slot % 8) * stride; }
  const char *name(unsigned slot) const { return (const char *)record(slot); }
  uint8_t pixel(unsigned slot, unsigned index) const {
    return (record(slot)[18 + index/4] >> (2 * (index%4))) & 3;
  }
  uint16_t color(unsigned slot, unsigned index) const {
    const uint8_t *p = record(slot) + 12 + 2*index;
    return p[0] | uint16_t(p[1]) << 8;
  }
};
extern PortraitPack portraits;
