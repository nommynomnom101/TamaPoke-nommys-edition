#include "pedometer.h"
#include "authority_config.h"
#include <math.h>

// Software magnitude thresholds adapted from Squithy/TamaPokeLAN (MIT).
// Require hysteresis and a plausible three-strike cadence before crediting a walk.
uint8_t StepDetector::sample(uint32_t nowMs, float x, float y, float z) {
  const float magnitude = sqrtf(x * x + y * y + z * z);
  if (!isfinite(magnitude) || magnitude > 3.5f) return 0;
  if (nowMs - sampleAt > 200) {
    filtered = 1.0f;
    cadence = 0;
    armed = true;
  }
  sampleAt = nowMs;
  filtered += 0.60f * (magnitude - filtered);
  if (filtered <= 1.12f) armed = true;
  if (!armed || filtered < 1.32f) return 0;
  armed = false;
  const uint32_t interval = nowMs - peakAt;
  peakAt = nowMs;
  if (!cadence || interval > 1200) { cadence = 1; return 0; }
  if (interval < 240) { cadence = 1; return 0; }
  if (cadence < 3) return ++cadence == 3 ? 3 : 0;
  return 1;
}

#if TAMAPOKE_AUTHORITY_GAMEPLAY && defined(ARDUINO_ARCH_ESP32)
#include "pin_config.h"
#include "pedometer_sensor.h"
#include <Wire.h>

namespace {
SensorQMI8658 imu;
StepDetector stepDetector;
bool imuReady = false;
uint8_t readFailures = 0;
uint32_t sampledAt = 0;
}

void pedometerBegin() {
  Serial.println("BOOT: QMI8658 begin");
  imuReady = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL) &&
    configurePedometerSensor(imu);
  Serial.println(imuReady ? "QMI8658 software pedometer ready" : "QMI8658 unavailable");
}

uint8_t pedometerPoll(uint32_t nowMs) {
  if (!imuReady || nowMs - sampledAt < 30) return 0;
  sampledAt = nowMs;
  float x, y, z;
  if (!readPedometerAcceleration(imu, x, y, z)) {
    if (++readFailures >= 5) {
      imuReady = false;
      Serial.println("QMI8658 pedometer suspended after I2C read failures");
    }
    return 0;
  }
  readFailures = 0;
  return stepDetector.sample(nowMs, x, y, z);
}
#else
void pedometerBegin() {}
uint8_t pedometerPoll(uint32_t) { return 0; }
#endif
