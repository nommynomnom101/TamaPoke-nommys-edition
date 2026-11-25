#include "rtcbat.h"
#include "pin_config.h"  // define XPOWERS_CHIP_AXP2101
#include <Wire.h>
#include <time.h>
#include <SensorPCF85063.hpp>
#include <esp_system.h>
#include <esp_attr.h>

static SensorPCF85063 rtc;

static bool rtcOk = false;


bool rtcBegin() {
  rtcOk = rtc.begin(Wire, IIC_SDA, IIC_SCL);
  if (!rtcOk) Serial.println("PCF85063 no detectado");
  return rtcOk;
}

static bool rtcReadRegisters(uint8_t first, uint8_t *bytes, size_t count) {
  Wire.beginTransmission(PCF85063_SLAVE_ADDRESS);
  Wire.write(first);
  if (Wire.endTransmission(false) || Wire.requestFrom(PCF85063_SLAVE_ADDRESS, count) != count)
    return false;
  for (size_t i = 0; i < count; ++i) {
    const int value = Wire.read();
    if (value < 0) return false;
    bytes[i] = static_cast<uint8_t>(value);
  }
  return true;
}

static int rtcBcd(uint8_t bits) {
  if ((bits >> 4) > 9 || (bits & 15) > 9) return -1;
  return (bits >> 4) * 10 + (bits & 15);
}

uint32_t rtcReadVerifiedEpoch() {
  uint8_t control, date[7];
  // CTRL1 must indicate a running 24-hour clock. Seconds bit 7 reports
  // oscillator stop since last set. A single burst captures the calendar.
  if (!rtcReadRegisters(0x00, &control, 1) || (control & 0x22) ||
      !rtcReadRegisters(0x04, date, sizeof(date)) || (date[0] & 0x80)) return 0;

  const int second = rtcBcd(date[0]), minute = rtcBcd(date[1] & 0x7f);
  const int hour = rtcBcd(date[2] & 0x3f), day = rtcBcd(date[3] & 0x3f);
  const int month = rtcBcd(date[5] & 0x1f), year = rtcBcd(date[6]);
  if (second < 0 || second > 59 || minute < 0 || minute > 59 || hour < 0 || hour > 23 ||
      day < 1 || day > 31 || month < 1 || month > 12 || year < 25) return 0;

  struct tm calendar = {};
  calendar.tm_year = 100 + year;
  calendar.tm_mon = month - 1;
  calendar.tm_mday = day;
  calendar.tm_hour = hour;
  calendar.tm_min = minute;
  calendar.tm_sec = second;
  const time_t epoch = mktime(&calendar); // Firmware uses UTC.
  if (epoch <= 0 || calendar.tm_mon != month - 1 || calendar.tm_mday != day) return 0;
  return static_cast<uint32_t>(epoch);
}

uint32_t rtcEpoch() {
  if (!rtcOk) return 0;
  RTC_DateTime t = rtc.getDateTime();
  if (t.getYear() < 2025 || t.getYear() > 2120) return 0;  // sin hora valida
  struct tm tmv = {};
  tmv.tm_year = t.getYear() - 1900;
  tmv.tm_mon = t.getMonth() - 1;
  tmv.tm_mday = t.getDay();
  tmv.tm_hour = t.getHour();
  tmv.tm_min = t.getMinute();
  tmv.tm_sec = t.getSecond();
  time_t e = mktime(&tmv);  // TZ por defecto = UTC, consistente con gmtime_r
  return e > 0 ? (uint32_t)e : 0;
}

void rtcSetEpoch(uint32_t e) {
  if (!rtcOk) return;
  time_t tt = e;
  struct tm tmv;
  gmtime_r(&tt, &tmv);
  rtc.setDateTime(RTC_DateTime(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                               tmv.tm_hour, tmv.tm_min, tmv.tm_sec));
}


namespace {
bool powerRead(uint8_t address, uint8_t reg, uint8_t *data, size_t count) {
  Wire.beginTransmission(address); Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(address, count) != count) return false;
  for (size_t i = 0; i < count; ++i) {
    const int value = Wire.read();
    if (value < 0) return false;
    data[i] = value;
  }
  return true;
}
bool powerWrite(uint8_t address, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(address); Wire.write(reg); Wire.write(value);
  return Wire.endTransmission() == 0;
}
PowerHardware hardware{powerRead, powerWrite};
PowerButton button;
PowerSample cached;
bool sampled = false, longPending = false;
bool firstButtonPoll = true;
uint32_t lastButton = 0;
int bootOn = -1, bootOff = -1;
struct RetainedPower { uint32_t magic, inverse, event, boots; };
RTC_NOINIT_ATTR RetainedPower retainedPower;
uint32_t previousEvent = 0;
const char *eventName(uint32_t e) {
  return e == 1 ? "boot" : e == 2 ? "display-off" : e == 3 ? "display-wake" : "unavailable";
}
}

void powerBoot() {
  // RTC RAM is evidence only. Complete battery/PMU power loss can erase it.
  const bool valid = esp_reset_reason() != ESP_RST_POWERON &&
    retainedPower.magic == 0x54504f57 && retainedPower.inverse == ~0x54504f57u &&
    retainedPower.event >= 1 && retainedPower.event <= 3;
  previousEvent = valid ? retainedPower.event : 0;
  const uint32_t boots = valid ? retainedPower.boots + 1 : 1;
  retainedPower = {0x54504f57, ~0x54504f57u, 1, boots};
  Serial.printf("POWER boot reset=%d prior-retained=%s boots-retained=%lu (not a PMU cause)\n",
    int(esp_reset_reason()), eventName(previousEvent), (unsigned long)boots);
}
void powerScreenEvent(bool off) {
  retainedPower.event = off ? 2 : 3;
  Serial.printf("POWER event=%s uptime_ms=%lu\n", eventName(retainedPower.event), (unsigned long)millis());
}

bool batBegin() {
  // XPowersLib begin() unconditionally disables TS measurement in this installed
  // version. Use checked registers instead, preserving all charger protections.
  const bool ok = hardware.begin();
  bootOn = hardware.reg(0x20); bootOff = hardware.reg(0x21);
  sampled = false;
  if (!ok) Serial.println("AXP2101 unavailable: battery and USB state UNKNOWN");
  return ok;
}
void pmuEnablePanel() {
  if (!hardware.initialized || !hardware.modify(0x34, 0x96, 0x1f, 28) ||
      !hardware.modify(0x34, 0x90, 0x10, 0x10))
    Serial.println("POWER panel BLDO1 initialization failed");
}
const PowerSample &powerSample() {
  const uint32_t now = millis();
  if (!sampled || now - cached.sampledAt >= 5000) {
    sampled = true; cached = hardware.sample(now);
  }
  return cached;
}
int batPercent() { return powerSample().percent; }
bool batCharging() { return powerSample().charging == 1; }
bool usbPresent() { return powerSample().usb == 1; }
void pwrSetup() {
  button = PowerButton(); button.started = millis();
  firstButtonPoll = true;
  if (!hardware.initialized) return;
  // Preserve all other IRQ masks and fault latches. Four seconds remains the
  // intentional physical shutdown action; do not alter cutoff/charger settings.
  const bool ok = hardware.modify(0x34, 0x27, 0x0c, 0) &&
    hardware.modify(0x34, 0x22, 3, 2) &&
    hardware.modify(0x34, 0x41, 8, 8) && powerWrite(0x34, 0x49, 8);
  if (!ok) Serial.println("POWER key IRQ configuration failed; EXIO4 still polled");
}
bool pwrShortPressed() {
  const uint32_t now = millis();
  if (now - lastButton < 20) return false;
  lastButton = now;
  if (firstButtonPoll) {
    firstButtonPoll = false;
    button.started = now;
    hardware.shortIrq(); // discard a boot-held key even if EXIO4 is unavailable
    button.update(now, hardware.buttonLevel(), false);
    return false;
  }
  const bool event = button.update(now, hardware.buttonLevel(), hardware.shortIrq());
  if (button.longPress) longPending = true;
  return event;
}
bool pwrLongPressed() { const bool hit = longPending; longPending = false; return hit; }
void powerStatus(bool off, uint8_t brightness) {
  const auto &s = powerSample();
  Serial.printf("POWER STATUS pmu=%s sample_ms=%lu battery=%s vbat_mV=%d pct=%d usb=%d charging=%d charger_state=%d vsys_mV=%d vbus_mV=%d\n",
    s.initialized ? "initialized" : "unavailable", (unsigned long)s.sampledAt,
    s.battery < 0 ? "unavailable" : s.battery ? "detected" : "not-detected",
    s.millivolts, s.percent, s.usb, s.charging, s.chargeState, s.vsys, s.vbus);
  Serial.printf("POWER reset=%d uptime_ms=%lu screen=%s brightness=%u last=%s prior_boot_event=%s exio4=%d boot_on=%d boot_off=%d\n",
    int(esp_reset_reason()), (unsigned long)millis(), off ? "off" : "on", brightness,
    eventName(retainedPower.event), eventName(previousEvent), hardware.buttonLevel(), bootOn, bootOff);
  Serial.printf("POWER raw (-1=unavailable): status=%d/%d watchdog_ctrl=%d/%d irq=%d/%d/%d rails=%d/%d TS=%d charger_ctrl=%d ichg=%d vchg=%d voff=%d long_key=%d\n",
    hardware.reg(0), hardware.reg(1), hardware.reg(0x18), hardware.reg(0x19),
    hardware.reg(0x48), hardware.reg(0x49), hardware.reg(0x4a), hardware.reg(0x80), hardware.reg(0x90),
    hardware.reg(0x50), hardware.reg(0x18), hardware.reg(0x62), hardware.reg(0x64), hardware.reg(0x24), hardware.reg(0x22));
}
