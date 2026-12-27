#pragma once
#include "checkpoint_wire.h"
#include "farm.h"

inline constexpr char PLAYER_CHECKPOINT_KEY_A[] = "plcp_a";
inline constexpr char PLAYER_CHECKPOINT_KEY_B[] = "plcp_b";
constexpr size_t PLAYER_DEX_BYTES = 102;  // National Dex IDs 1..809
constexpr size_t PLAYER_GYM_REGIONS = 7;
constexpr size_t PLAYER_NAME_BYTES = 12;
constexpr size_t PLAYER_PAYLOAD_BYTES = 280;
constexpr size_t PLAYER_CHECKPOINT_BYTES = CheckpointWire::HEADER + PLAYER_PAYLOAD_BYTES;
constexpr size_t PLAYER_PAYLOAD_V2_BYTES = PLAYER_PAYLOAD_BYTES + 8 + ITEM_COUNT;
constexpr size_t PLAYER_CHECKPOINT_V2_BYTES = CheckpointWire::HEADER + PLAYER_PAYLOAD_V2_BYTES;

constexpr size_t PLAYER_PAYLOAD_V3_BYTES = PLAYER_PAYLOAD_V2_BYTES + 4 + FARM_PLOTS * 11;
constexpr size_t PLAYER_CHECKPOINT_V3_BYTES = CheckpointWire::HEADER + PLAYER_PAYLOAD_V3_BYTES;

struct PlayerState {
  char trainerName[PLAYER_NAME_BYTES] = "";
  uint8_t avatar = 0, region = 7;
  uint8_t language = 1, volume = 7;
  bool sound = true;
  uint8_t dex[PLAYER_DEX_BYTES] = {}, shinyDex[PLAYER_DEX_BYTES] = {};
  uint16_t badges[PLAYER_GYM_REGIONS] = {}, hardBadges[PLAYER_GYM_REGIONS] = {};
  uint16_t streak = 0, bestStreak = 0;
  uint32_t lastCareDay = 0;
  uint16_t totalMedals = 0, lastMilestone = 0;
  uint16_t gameHi = 0, strHi = 0, spdHi = 0;
  uint32_t wildDueEpoch = 0;
  PlayerEconomy economy;
  FarmState farm;
};

class PlayerCheckpointStore {
public:
  CheckpointResult load(PlayerState &out) const;
  CheckpointResult write(const PlayerState &state);

private:
  CheckpointWire::Writer writer;
};

namespace CheckpointWire {
extern const Format player;
size_t playerPayloadSize(const PlayerState &state);
bool encodePlayer(const PlayerState &state, uint8_t *out, size_t size = PLAYER_PAYLOAD_BYTES);
bool decodePlayer(const uint8_t *bytes, PlayerState &out, size_t size = PLAYER_PAYLOAD_BYTES);
void sealPlayer(uint8_t *bytes, size_t payloadSize, uint32_t generation);
}
