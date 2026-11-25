#pragma once
#include <stdint.h>
#include <stddef.h>

// -1 always means unavailable, never a fabricated USB supply or empty battery.
struct PowerSample {
  bool initialized = false;
  int battery = -1, millivolts = -1, percent = -1, usb = -1, charging = -1;
  int vsys = -1, vbus = -1, chargeState = -1;
  uint32_t sampledAt = 0;
};

enum class BatteryLevel : uint8_t { Unknown, Normal, Low, Critical };
struct BatteryPolicy {
  BatteryLevel level = BatteryLevel::Unknown;
  uint8_t lowCount = 0, criticalCount = 0;
  bool saveAttempted = false;
  bool update(const PowerSample &s) {
    const auto before = level;
    if (s.usb == 1) {
      level = BatteryLevel::Normal; lowCount = criticalCount = 0;
      // Rearm only after actual recovery, not an intermittent USB connector.
      if (s.percent >= 20 && s.millivolts >= 3700) saveAttempted = false;
    } else if (s.battery != 1 || s.usb < 0 || s.millivolts < 2500 ||
               s.millivolts > 4500 || s.percent < 0 || s.percent > 100) {
      lowCount = criticalCount = 0;
      // Keep an existing protective state across transient I2C failure.
      if (level != BatteryLevel::Low && level != BatteryLevel::Critical)
        level = BatteryLevel::Unknown;
    } else {
      const bool low = s.percent <= 15 || s.millivolts <= 3550;
      const bool critical = s.percent <= 5 || s.millivolts <= 3350;
      lowCount = low ? (lowCount < 3 ? lowCount + 1 : 3) : 0;
      criticalCount = critical ? (criticalCount < 3 ? criticalCount + 1 : 3) : 0;
      if (criticalCount >= 3) level = BatteryLevel::Critical;
      else if (lowCount >= 3 && level != BatteryLevel::Critical) level = BatteryLevel::Low;
      else if (s.percent >= 20 && s.millivolts >= 3700) {
        level = BatteryLevel::Normal; saveAttempted = false;
      } else if (level == BatteryLevel::Unknown && !low) level = BatteryLevel::Normal;
    }
    return before != level;
  }
};

// Both sources describe one physical key. Debounced EXIO4 is preferred; the
// latched PMU IRQ also captures a complete short press during a blocking save.
struct PowerButton {
  int raw = -1, stable = -1;
  uint32_t changed = 0, pressedAt = 0, emittedAt = 0, started = 0;
  bool armed = false, tracking = false, longSent = false, emitted = false;
  bool longPress = false;
  bool update(uint32_t now, int level, bool irq) {
    longPress = false;
    if (level >= 0) {
      if (raw != level) { raw = level; changed = now; }
      if (now - changed >= 35 && stable != raw) {
        stable = raw;
        if (!stable) {
          const bool shortPress = tracking && !longSent && now - pressedAt < 1500;
          if (!armed || longSent) { emittedAt = now; emitted = true; }
          armed = true; tracking = false;
          if (shortPress) { emittedAt = now; emitted = true; return true; }
        } else if (armed) {
          tracking = true; pressedAt = now; longSent = false;
        }
      }
      if (tracking && stable == 1 && now - pressedAt >= 1200 && !longSent) {
        longPress = longSent = true;
      }
    }
    if (irq && now - started >= 1000 && !tracking && (level < 0 || level == 0) &&
        (armed || level < 0) && (!emitted || now - emittedAt >= 750)) {
      emitted = true; emittedAt = now; return true;
    }
    return false;
  }
};

// Checked register transport, shared by hardware and fault-injection tests.
// Addresses/bits follow AXP2101 and the non-C Waveshare hardware reference.
struct PowerHardware {
  using Read = bool (*)(uint8_t, uint8_t, uint8_t *, size_t);
  using Write = bool (*)(uint8_t, uint8_t, uint8_t);
  Read read; Write write;
  bool initialized = false, buttonReady = false;
  uint8_t buttonPolarity = 0;
  bool modify(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t value) {
    uint8_t old;
    return read(addr, reg, &old, 1) && write(addr, reg, (old & ~mask) | (value & mask));
  }
  bool begin() {
    uint8_t id;
    initialized = read(0x34, 0x03, &id, 1) && (id & 0xcf) == 0x4a;
    if (initialized) {
      // Enable telemetry only; preserve TS, charging, thermal and cutoff settings.
      initialized = modify(0x34, 0x68, 1, 1) && modify(0x34, 0x30, 0x0d, 0x0d);
    }
    // Read/modify configuration only. Never write output/polarity registers.
    buttonReady = modify(0x20, 0x03, 0x10, 0x10) && read(0x20, 2, &buttonPolarity, 1);
    return initialized;
  }
  int reg(int address) const {
    uint8_t value;
    return initialized && read(0x34, address, &value, 1) ? value : -1;
  }
  int voltage(uint8_t address, uint8_t mask) const {
    uint8_t data[2];
    if (!initialized || !read(0x34, address, data, 2)) return -1;
    const int value = ((data[0] & mask) << 8) | data[1];
    return value > 0 ? value : -1;
  }
  PowerSample sample(uint32_t now) const {
    PowerSample s; s.initialized = initialized; s.sampledAt = now;
    const int a = reg(0), b = reg(1);
    if (a < 0 || b < 0) return s;
    s.battery = (a >> 3) & 1;
    s.usb = (a & 0x20) && !(b & 8) ? 1 : 0;
    s.charging = (b >> 5) == 1;
    s.chargeState = b & 7;
    s.vsys = voltage(0x3a, 0x3f);
    if (s.usb) s.vbus = voltage(0x38, 0x3f);
    if (s.battery) {
      s.millivolts = voltage(0x34, 0x1f);
      const int pct = reg(0xa4);
      if (pct >= 0 && pct <= 100) s.percent = pct;
    }
    return s;
  }
  int buttonLevel() const {
    uint8_t value;
    return buttonReady && read(0x20, 0, &value, 1) ? (((value ^ buttonPolarity) >> 4) & 1) : -1;
  }
  bool shortIrq() {
    const int value = reg(0x49);
    // W1C only the consumed short-key bit; leave electrical fault evidence.
    return value >= 0 && (value & 8) && write(0x34, 0x49, 8);
  }
};
