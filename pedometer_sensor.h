#pragma once

// Use the same class definition as SensorLib's compiled QMI8658 .cpp. The
// deprecated top-level SensorQMI8658.hpp defines an incompatible namesake.
#include <sensor/imu/qmi8658/SensorQMI8658.hpp>
#include <sensor/imu/qmi8658/SensorQMI8658_Reg.hpp>
#include <sensor/AccelerometerUtils.hpp>

inline bool configurePedometerSensor(SensorQMI8658 &imu) {
  return imu.configAccel(SensorQMI8658::AccelRange::FS_2G,
                        SensorQMI8658::AccelODR::ODR_LP_128Hz) &&
         // SensorLib converts this enum to a float, then selects a normal ODR.
         // Retain the original low-power 128 Hz register setting explicitly.
         imu.updateBits(QMI8658Regs::REG_CTRL2, 0x0f, QMI8658Regs::ACCEL_ODR_LP_128HZ) == 0 &&
         imu.enableAccel();
}

inline bool readPedometerAcceleration(SensorQMI8658 &imu, float &x, float &y, float &z) {
  AccelerometerData sample{};
  if (!imu.readAccel(sample)) return false;
  // The current driver returns m/s²; StepDetector thresholds are in g.
  x = AccelerometerUtils::mps2ToG(sample.mps2.x);
  y = AccelerometerUtils::mps2ToG(sample.mps2.y);
  z = AccelerometerUtils::mps2ToG(sample.mps2.z);
  return true;
}
