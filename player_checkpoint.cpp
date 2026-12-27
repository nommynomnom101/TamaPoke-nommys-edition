#include "player_checkpoint.h"
#include "pokemon_record_wire.h"
#include "avatars.h"
#include "i18n.h"
#include "trainers.h"

namespace CheckpointWire {
using namespace PokemonRecordWire;
namespace {
using Status = CheckpointStatus;
constexpr uint8_t V1_REGIONS = 8;
constexpr size_t NAME = 36;
constexpr size_t DEX = NAME + PLAYER_NAME_BYTES;
constexpr size_t SHINY = DEX + PLAYER_DEX_BYTES;
constexpr size_t BADGES = SHINY + PLAYER_DEX_BYTES;

static_assert(BADGES + 4 * PLAYER_GYM_REGIONS == PLAYER_PAYLOAD_BYTES &&
              ITEM_COUNT == 12 && PLAYER_CHECKPOINT_V3_BYTES <= MAX_BYTES, "TPPL dimensions");
static_assert(DEX_COUNT == 809 && REGION_COUNT == V1_REGIONS && REGION_ALL == 7 &&
              GYM_REGIONS == PLAYER_GYM_REGIONS && AVATAR_COUNT == 8 && LANG_COUNT == 6,
              "Map game data explicitly when extending TPPL v1");

bool valid(const PlayerState &s) {
  if (!s.farm.valid() || s.economy.wallet > WALLET_CAP || s.economy.bag[ITEM_NONE]) return false;
  for (uint8_t count : s.economy.bag) if (count > BAG_STACK_MAX) return false;
  return s.avatar < 8 && s.region < V1_REGIONS && s.language < 6 && s.volume <= 10 &&
         s.trainerName[PLAYER_NAME_BYTES - 1] == 0 &&
         !(s.dex[PLAYER_DEX_BYTES - 1] & 0xfe) && !(s.shinyDex[PLAYER_DEX_BYTES - 1] & 0xfe);
}

Status validatePlayer(uint16_t frameVersion, const uint8_t *bytes, size_t length) {
  if (frameVersion != 1 && frameVersion != 2 && frameVersion != 3) return Status::UnsupportedVersion;
  if (length != (frameVersion == 1 ? PLAYER_PAYLOAD_BYTES :
                 frameVersion == 2 ? PLAYER_PAYLOAD_V2_BYTES : PLAYER_PAYLOAD_V3_BYTES))
    return Status::InvalidSize;
  PlayerState state;
  return decodePlayer(bytes, state, length) && playerPayloadSize(state) == length
    ? Status::Ok : Status::Corrupt;
}
}

const Format player = {"TPPL", {PLAYER_CHECKPOINT_KEY_A, PLAYER_CHECKPOINT_KEY_B},
                       PLAYER_CHECKPOINT_V3_BYTES, validatePlayer, 3};

size_t playerPayloadSize(const PlayerState &state) {
  if (state.farm.started) return PLAYER_PAYLOAD_V3_BYTES;
  return state.economy.checkpointV2 || !(state.economy == PlayerEconomy{})
    ? PLAYER_PAYLOAD_V2_BYTES : PLAYER_PAYLOAD_BYTES;
}

void sealPlayer(uint8_t *bytes, size_t payloadSize, uint32_t generation) {
  Format wire = player;
  wire.writeVersion = payloadSize == PLAYER_PAYLOAD_BYTES ? 1 : payloadSize == PLAYER_PAYLOAD_V2_BYTES ? 2 : 3;
  seal(wire, bytes, HEADER + payloadSize, generation);
}

bool encodePlayer(const PlayerState &s, uint8_t *bytes, size_t size) {
  if (!valid(s) || (size != playerPayloadSize(s) &&
      !(size == PLAYER_PAYLOAD_V2_BYTES && !s.farm.started))) return false;
  memset(bytes, 0, size);
  put16(bytes, PLAYER_DEX_BYTES);
  bytes[2] = PLAYER_GYM_REGIONS;
  bytes[3] = V1_REGIONS;
  bytes[4] = PLAYER_NAME_BYTES;
  bytes[5] = s.avatar;
  bytes[6] = s.region;
  bytes[7] = s.sound;
  bytes[8] = s.language;
  bytes[9] = s.volume;
  put16(bytes + 12, s.streak);
  put16(bytes + 14, s.bestStreak);
  put32(bytes + 16, s.lastCareDay);
  put16(bytes + 20, s.totalMedals);
  put16(bytes + 22, s.lastMilestone);
  put16(bytes + 24, s.gameHi);
  put16(bytes + 26, s.strHi);
  put16(bytes + 28, s.spdHi);
  put32(bytes + 32, s.wildDueEpoch);
  memcpy(bytes + NAME, s.trainerName, strlen(s.trainerName));
  memcpy(bytes + DEX, s.dex, sizeof(s.dex));
  memcpy(bytes + SHINY, s.shinyDex, sizeof(s.shinyDex));
  for (size_t i = 0; i < PLAYER_GYM_REGIONS; ++i) {
    put16(bytes + BADGES + 2 * i, s.badges[i]);
    put16(bytes + BADGES + 2 * (i + PLAYER_GYM_REGIONS), s.hardBadges[i]);
  }
  if (size >= PLAYER_PAYLOAD_V2_BYTES) {
    put32(bytes + PLAYER_PAYLOAD_BYTES, s.economy.steps);
    put32(bytes + PLAYER_PAYLOAD_BYTES + 4, s.economy.wallet);
    memcpy(bytes + PLAYER_PAYLOAD_BYTES + 8, s.economy.bag, sizeof(s.economy.bag));
  }
  if (size == PLAYER_PAYLOAD_V3_BYTES) {
    auto p = bytes + PLAYER_PAYLOAD_V2_BYTES;
    *p++ = 1; // Farm schema
    for (auto count : s.farm.stock) *p++ = count;
    for (const auto &plot : s.farm.plots) {
      put64(p, plot.worker);
      put16(p + 8, plot.remaining);
      p[10] = plot.crop;
      p += 11;
    }
  }
  return true;
}

bool decodePlayer(const uint8_t *bytes, PlayerState &out, size_t size) {
  if ((size != PLAYER_PAYLOAD_BYTES && size != PLAYER_PAYLOAD_V2_BYTES && size != PLAYER_PAYLOAD_V3_BYTES) ||
      get16(bytes) != PLAYER_DEX_BYTES || bytes[2] != PLAYER_GYM_REGIONS ||
      bytes[3] != V1_REGIONS || bytes[4] != PLAYER_NAME_BYTES || bytes[7] > 1 ||
      get16(bytes + 10) || get16(bytes + 30))
    return false;

  PlayerState state;
  state.avatar = bytes[5];
  state.region = bytes[6];
  state.sound = bytes[7];
  state.language = bytes[8];
  state.volume = bytes[9];
  state.streak = get16(bytes + 12);
  state.bestStreak = get16(bytes + 14);
  state.lastCareDay = get32(bytes + 16);
  state.totalMedals = get16(bytes + 20);
  state.lastMilestone = get16(bytes + 22);
  state.gameHi = get16(bytes + 24);
  state.strHi = get16(bytes + 26);
  state.spdHi = get16(bytes + 28);
  state.wildDueEpoch = get32(bytes + 32);
  memcpy(state.trainerName, bytes + NAME, sizeof(state.trainerName));
  memcpy(state.dex, bytes + DEX, sizeof(state.dex));
  memcpy(state.shinyDex, bytes + SHINY, sizeof(state.shinyDex));
  for (size_t i = 0; i < PLAYER_GYM_REGIONS; ++i) {
    state.badges[i] = get16(bytes + BADGES + 2 * i);
    state.hardBadges[i] = get16(bytes + BADGES + 2 * (i + PLAYER_GYM_REGIONS));
  }
  if (size >= PLAYER_PAYLOAD_V2_BYTES) {
    state.economy.checkpointV2 = true;
    state.economy.steps = get32(bytes + PLAYER_PAYLOAD_BYTES);
    state.economy.wallet = get32(bytes + PLAYER_PAYLOAD_BYTES + 4);
    memcpy(state.economy.bag, bytes + PLAYER_PAYLOAD_BYTES + 8, sizeof(state.economy.bag));
  }
  if (size == PLAYER_PAYLOAD_V3_BYTES) {
    const auto *p = bytes + PLAYER_PAYLOAD_V2_BYTES;
    if (*p++ != 1) return false;
    state.farm.started = true;
    for (auto &count : state.farm.stock) count = *p++;
    for (auto &plot : state.farm.plots) {
      plot.worker = get64(p);
      plot.remaining = get16(p + 8);
      plot.crop = p[10];
      p += 11;
    }
  }
  if (!valid(state)) return false;
  for (size_t i = strlen(state.trainerName); i < sizeof(state.trainerName); ++i)
    if (state.trainerName[i]) return false;
  out = state;
  return true;
}
}

CheckpointResult PlayerCheckpointStore::load(PlayerState &out) const {
  uint8_t bytes[PLAYER_CHECKPOINT_V3_BYTES];
  auto result = CheckpointWire::scan(CheckpointWire::player, writer.unverified(), bytes);
  if (result.status == CheckpointStatus::Ok)
    CheckpointWire::decodePlayer(bytes + CheckpointWire::HEADER, out,
        PokemonRecordWire::get32(bytes + 8) - CheckpointWire::HEADER);
  return result;
}

CheckpointResult PlayerCheckpointStore::write(const PlayerState &state) {
  using Status = CheckpointStatus;
  const auto &format = CheckpointWire::player;
  if (writer.suspended()) return writer.put(format, 0, nullptr, 0);

  uint8_t bytes[PLAYER_CHECKPOINT_V3_BYTES];
  const size_t payload = CheckpointWire::playerPayloadSize(state);
  if (!CheckpointWire::encodePlayer(state, bytes + CheckpointWire::HEADER, payload)) {
    CheckpointResult result;
    result.status = Status::InvalidSnapshot;
    return result;
  }
  auto result = CheckpointWire::scan(format);
  if (result.status != Status::Ok && result.status != Status::Missing) return result;
  const int target = result.status == Status::Missing ? 0 : 1 - result.slot;
  CheckpointWire::sealPlayer(bytes, payload, result.generation + 1);
  auto written = writer.put(format, target, bytes, CheckpointWire::HEADER + payload);
  written.slots[1 - target] = result.slots[1 - target];
  return written;
}
