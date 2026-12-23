#pragma once
#include "authority_config.h"
#include <Arduino.h>
#include "dex.h"
#include "items.h"
#include "moves.h"
#include <Preferences.h>

#define WILD_MIN_MINUTES 20
#define WILD_MAX_MINUTES 60
#define WILD_RETRY_MS (5UL * 60UL * 1000UL)
#define WILD_MIN_EPOCH 1577836800UL  // 2020-01-01
#define WILD_MAX_EPOCH 4102444800UL  // 2100-01-01

class WildScheduler {
public:
  bool begin(uint32_t nowEpoch);
  bool due(uint32_t nowEpoch) const;
  // Consumes one offer before it is displayed and durably schedules the next.
  // This prevents a reboot while the popup is visible from repeating it.
  bool consumeOffer(uint32_t nowEpoch);
  // Called only from the idle/main-screen gate. A failed NVS operation is
  // retried at most once every five minutes, never once per frame.
  bool recover(uint32_t nowEpoch, uint32_t nowMs);
  uint32_t nextDue() const { return dueEpoch; }
  void restoreDeadline(uint32_t epoch) { dueEpoch = epoch; }  // RAM only
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  // The caller commits the new deadline before exposing an offer.
  bool advanceCheckpointDeadline(uint32_t nowEpoch, bool &offer);
#endif

private:
  Preferences prefs;
  bool opened = false;
  bool healthy = false;
  uint32_t dueEpoch = 0;
  uint32_t lastRetryMs = 0;
  bool errorReported = false;
  bool schedule(uint32_t nowEpoch);
  bool validNow(uint32_t nowEpoch) const;
};

extern WildScheduler wildScheduler;

// Existing regional rarity values provide species difficulty. ITEM_NONE is
// the scheduled encounter's free attempt, with standard ball strength.
uint8_t wildCaptureChance(uint16_t hp, uint16_t maxHp, uint8_t rarity = R_COMUN,
                          ItemKey ball = ITEM_NONE, uint8_t ailment = AIL_NONE);
