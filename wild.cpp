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

uint8_t wildCaptureChance(uint16_t hp, uint16_t maxHp, uint8_t rarity, ItemKey ball, uint8_t ailment) {
  if (!hp || !maxHp || rarity > R_LEGENDARIO) return 0;
  if (ball == IT_MASTERBALL) return 100;
  if (ball != ITEM_NONE && !itemIsBall(ball)) return 0;
  // Piecewise linear curves at 0, 10, 25, 50, 75 and 100% remaining HP.
  // Evolved species are intermediate, rare and legendary species harder.
  static const uint8_t health[] = {0, 10, 25, 50, 75, 100};
  static const uint8_t chance[][6] = {
    {60, 50, 38, 22, 12, 7}, {85, 75, 60, 40, 25, 15},
    {35, 25, 15, 8, 4, 2}, {15, 10, 6, 3, 2, 1}
  };
  uint32_t remaining = min<uint32_t>(10000, (uint32_t)hp * 10000 / maxHp);
  uint8_t i = 0;
  while (i < 4 && remaining > health[i + 1] * 100U) ++i;
  const uint32_t span = (health[i + 1] - health[i]) * 100U;
  const uint32_t upper = health[i + 1] * 100U;
  const uint32_t base = chance[rarity][i + 1] * 100U +
      (chance[rarity][i] - chance[rarity][i + 1]) * (upper - remaining) * 100U / span;
  const uint32_t multiplier = ball == ITEM_NONE ? 100 : ITEMS[ball].amount;
  const uint32_t status = (ailment == AIL_SLEEP || ailment == AIL_FREEZE) ? 150
                        : (ailment == AIL_PARA || ailment == AIL_BURN || ailment == AIL_POISON) ? 125 : 100;
  return min<uint32_t>(95, (base * multiplier * status + 500000) / 1000000);
}
