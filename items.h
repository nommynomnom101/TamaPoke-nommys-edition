#pragma once
#include <stdint.h>
#include <string.h>

// Catalogue, prices, and starter kit adapted from Squithy/TamaPokeLAN (MIT),
// revision 2ab120c9f24f715fb024cec31e25d3d2f41d8cc0. Item IDs are append-only.
enum ItemKey : uint8_t {
  ITEM_NONE, IT_POKEBALL, IT_GREATBALL, IT_ULTRABALL, IT_MASTERBALL,
  IT_POTION, IT_SUPERPOTION, IT_HYPERPOTION, IT_FULLHEAL, IT_PROTEIN,
  IT_IRON, IT_CARBOS, ITEM_COUNT
};
enum class ItemUse : uint8_t { Ball, Heal, Cure, Training };

struct ItemEntry {
  const char *name;
  ItemUse use;
  uint16_t price;
  uint8_t amount;  // Catch multiplier (%), HP restored, or training points.
  uint8_t dropWeight;
};

inline constexpr ItemEntry ITEMS[ITEM_COUNT] = {
  {"",             ItemUse::Ball,        0,   0,  0},
  {"POKE BALL",    ItemUse::Ball,      200, 100, 30},
  {"GREAT BALL",   ItemUse::Ball,      600, 150, 15},
  {"ULTRA BALL",   ItemUse::Ball,     1200, 200,  6},
  {"MASTER BALL",  ItemUse::Ball,        0,   0,  1},
  {"POTION",       ItemUse::Heal,      300,  20, 20},
  {"SUPER POTION", ItemUse::Heal,      700,  50, 10},
  {"HYPER POTION", ItemUse::Heal,     1200, 120,  4},
  {"FULL HEAL",    ItemUse::Cure,      600,   0, 10},
  {"PROTEIN",      ItemUse::Training, 9800,   5,  8},
  {"IRON",         ItemUse::Training, 9800,   5,  8},
  {"CARBOS",       ItemUse::Training, 9800,   5,  8},
};

constexpr uint32_t WALLET_CAP = 999999;
constexpr uint8_t BAG_STACK_MAX = 99;

inline bool validItem(ItemKey item) { return item > ITEM_NONE && item < ITEM_COUNT; }
inline bool itemIsBall(ItemKey item) { return validItem(item) && ITEMS[item].use == ItemUse::Ball; }

struct PlayerEconomy {
  uint32_t steps = 0, wallet = 0;
  uint8_t bag[ITEM_COUNT] = {0, 5, 0, 0, 0, 3};
  bool checkpointV2 = false;

  bool operator==(const PlayerEconomy &other) const {
    return steps == other.steps && wallet == other.wallet && !memcmp(bag, other.bag, sizeof(bag));
  }
};
