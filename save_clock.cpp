#include "save_authority.h"
#include "pet.h"

OfflinePlan planOffline(const SaveState &state, uint32_t now, bool rebase) {
  const auto &life = state.lifecycle;
  const bool egg = life.kind == ActiveKind::Egg;
  OfflinePlan plan;
  plan.nextEpoch = life.seenEpoch;
  plan.anchorUncertain = life.anchorUncertain;
  plan.activeTickMs = egg ? life.eggTickMs :
    (state.pokemon && state.pokemon->care ? state.pokemon->care->activeTickMs : 0);
  if (!now || (!rebase && now <= life.seenEpoch)) return plan;
  plan.nextEpoch = now;
  plan.anchorUncertain = false;
  if (rebase || !life.seenEpoch || life.anchorUncertain || life.starterPick || life.handover || life.frozen ||
      life.ending != Ending::None)
    return plan;
  const uint32_t minutes = (now - life.seenEpoch) / 60;
  constexpr uint32_t MAX_OFFLINE_MINUTES = 14 * 24 * 60;
  if (minutes >= 2) {
    plan.minutes = min(minutes, MAX_OFFLINE_MINUTES);
    if (minutes < MAX_OFFLINE_MINUTES) plan.elapsedRemainderSeconds = (now - life.seenEpoch) % 60;
  }
  return plan;
}

void CheckpointSchedule::markDirty(uint32_t now) {
  if (dirty || suspended) return;
  dirtySince = now;
  dirty = true;
}

bool CheckpointSchedule::due(uint32_t now, bool idle) const {
  return dirty && !suspended &&
    (now - dirtySince >= 10 * PET_TICK_MS || (idle && now - dirtySince >= 5 * PET_TICK_MS));
}

void CheckpointSchedule::finished(bool verified) {
  if (verified) dirty = false;
  else suspended = true;
}
