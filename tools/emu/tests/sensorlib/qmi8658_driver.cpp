// Compile against the installed, REAL SensorLib QMI8658 .cpp, without Arduino.
// Only register transport and time are simulated. Run with AddressSanitizer.
#ifdef TAMAPOKE_REPRO_OLD_QMI_ABI
#include <SensorQMI8658.hpp>
#else
#include "pedometer_sensor.h"
#endif
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>

static std::array<uint8_t, 256> regs;
static uint32_t now;
static bool ioFailure;
static bool bus(uint8_t addr, uint8_t reg, uint8_t *bytes, size_t size, bool indexed, bool write) {
  assert(addr == QMI8658_L_SLAVE_ADDRESS && indexed && size <= regs.size() - reg);
  if (ioFailure) return false;
  for (size_t i = 0; i < size; ++i) {
    if (write) regs[reg + i] = bytes[i];
    else bytes[i] = regs[reg + i];
  }
  if (write && reg == 0x60) regs[0x4d] = 0x80; // Reset complete
  if (write && reg == 0x0a) regs[0x2d] = bytes[0] ? 0x80 : 0; // Command ACK
  return true;
}

static uint32_t hal(SensorCommCustomHal::Operation op, void *p, void *) {
  if (op == SensorCommCustomHal::OP_DELAY) now += static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
  return now;
}

#ifndef TAMAPOKE_REPRO_OLD_QMI_ABI
// SensorLib's SensorHal has no virtual destructor. Dispose our custom transport
// HAL by its concrete type, including before beginLifecycle's failure cleanup.
// This host-only adapter does not alter the real QMI register implementation.
class SimulatedImu : public SensorQMI8658 {
  void disposeHal() { delete static_cast<SensorCommCustomHal *>(hal.release()); }
  bool initImpl(uint8_t param) override {
    const bool ok = SensorQMI8658::initImpl(param);
    if (!ok) disposeHal();
    return ok;
  }
public:
  ~SimulatedImu() override { disposeHal(); }
};
#endif

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef TAMAPOKE_REPRO_OLD_QMI_ABI
  SensorQMI8658 imu;
  regs[0] = 5;
  std::puts("Reproducing deprecated-header/current-object ABI mismatch");
  // Deliberately reproduce the release defect. This executable must fail.
  return imu.begin(COMM_I2C, bus, hal, QMI8658_L_SLAVE_ADDRESS) ? 0 : 1;
#else
  for (unsigned boot = 0; boot < 100; ++boot) {
    regs.fill(0);
    regs[0] = 5;
    ioFailure = false;
    SimulatedImu imu;
    assert(imu.begin(COMM_I2C, bus, hal, QMI8658_L_SLAVE_ADDRESS));
    assert(configurePedometerSensor(imu));
    assert((regs[3] & 0x7f) == 12 && (regs[8] & 1)); // ±2g, LP128, enabled
    regs[0x3a] = 0x40; // Z = 16384 counts = 1g at ±2g
    float x = 0, y = 0, z = 0;
    assert(readPedometerAcceleration(imu, x, y, z));
    assert(x == 0 && y == 0 && std::fabs(z - 1.0f) < 0.0001f);
    ioFailure = true;
    assert(!readPedometerAcceleration(imu, x, y, z));
    ioFailure = false;
  }
  regs.fill(0); // Wrong chip identity must fail initialization cleanly.
  SimulatedImu missing;
  assert(!missing.begin(COMM_I2C, bus, hal, QMI8658_L_SLAVE_ADDRESS));
  std::puts("PASS: 100 real-driver lifetimes, init/config/read, g units, failed reads and wrong ID");
  return 0;
#endif
}
