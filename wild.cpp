#include "authority_config.h"
#include "wild.h"

WildScheduler wildScheduler;

static uint32_t rollDeadline(uint32_t now) {
  const uint32_t minutes = (uint32_t)random(WILD_MIN_MINUTES, WILD_MAX_MINUTES + 1);
  return now + minutes * 60UL;
}

bool WildScheduler::validNow(uint32_t nowEpoch) const {
  return nowEpoch >= WILD_MIN_EPOCH && nowEpoch < WILD_MAX_EPOCH;
}

bool WildScheduler::schedule(uint32_t nowEpoch) {
  if (!opened || !validNow(nowEpoch)) return false;
  const uint32_t next = rollDeadline(nowEpoch);
  if (next < nowEpoch) {
    if (!errorReported) Serial.println("WILD ERROR: invalid RTC deadline");
    errorReported = true;
    healthy = false;
    return false;
  }
  if (prefs.putUInt("wdue", next) != 4 || prefs.getUInt("wdue", 0) != next) {
    if (!errorReported) Serial.println("WILD ERROR: schedule write failed");
    errorReported = true;
    healthy = false;
    return false;
  }
  dueEpoch = next;
  healthy = true;
  errorReported = false;
  return true;
}

#if TAMAPOKE_AUTHORITY_GAMEPLAY
bool WildScheduler::advanceCheckpointDeadline(uint32_t now, bool &offer) {
  offer = false;
  if (!validNow(now)) return false;
  const bool valid = dueEpoch >= WILD_MIN_EPOCH && dueEpoch <= now + WILD_MAX_MINUTES * 60UL;
  if (valid && now < dueEpoch) return false;
  offer = valid;
  dueEpoch = rollDeadline(now);
  return true;
}
#endif

bool WildScheduler::begin(uint32_t nowEpoch) {
  lastRetryMs = millis();
  opened = prefs.begin(TAMAPOKE_SAVE_NAMESPACE, false);
  if (!opened) {
    Serial.println("WILD ERROR: NVS open failed");
    errorReported = true;
    return false;
  }
  if (!validNow(nowEpoch)) {
    Serial.println("WILD ERROR: invalid RTC time");
    errorReported = true;
    return false;
  }
  dueEpoch = prefs.getUInt("wdue", 0);
  // An overdue deadline is legitimate after power-off. A deadline before the
  // supported clock range or more than one normal interval ahead is corrupt,
  // or was produced before an RTC rollback, and is replaced without backlog.
  healthy = dueEpoch >= WILD_MIN_EPOCH &&
            dueEpoch <= nowEpoch + WILD_MAX_MINUTES * 60UL;
  return healthy || schedule(nowEpoch);
}

bool WildScheduler::due(uint32_t nowEpoch) const {
  return opened && healthy && nowEpoch && nowEpoch >= dueEpoch;
}

bool WildScheduler::consumeOffer(uint32_t nowEpoch) {
  if (!due(nowEpoch)) return false;
  return schedule(nowEpoch);
}

bool WildScheduler::recover(uint32_t nowEpoch, uint32_t nowMs) {
  if (healthy) return true;
  if (!validNow(nowEpoch) || nowMs - lastRetryMs < WILD_RETRY_MS) return false;
  lastRetryMs = nowMs;
  if (!opened) {
    opened = prefs.begin(TAMAPOKE_SAVE_NAMESPACE, false);
    if (!opened) {
      if (!errorReported) Serial.println("WILD ERROR: NVS open failed");
      errorReported = true;
      return false;
    }
  }
  return schedule(nowEpoch);
}

uint8_t wildCaptureChance(uint16_t hp, uint16_t maxHp) {
  if (!maxHp) return 0;
  if (hp > maxHp) hp = maxHp;
  // 20% at full health, rising linearly to almost 80% at one HP.
  uint32_t missing = maxHp - hp;
  uint32_t chance = 20 + missing * 60UL / maxHp;
  return chance > 80 ? 80 : (uint8_t)chance;
}
