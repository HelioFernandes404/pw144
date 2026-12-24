#pragma once
// Whether the character may wear an item, and where it goes: the Client's own rules (0x5062e0,
// 0x500280; re/notes/items.md).
#include "game/items.h"
#include "game/reader.h"

#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

// The bag slot of an amulet for an empty amulet place (HP, then MP) and that place; nullopt: both worn, or none left.
struct SpareAmulet {
  int bagSlot = 0, place = 0;
  std::uint32_t tid = 0;
};
std::optional<SpareAmulet> spareAmulet(const std::vector<game::InventoryItem>& worn, const std::vector<game::InventoryItem>& bag);

// What is missing: "level", "str", "agi", "int", "vit", "class". Empty: it can be worn.
std::vector<std::string> wearBlocks(const game::ItemInfo& item, const game::Character& c);
// The equipment slot it takes: the first free one it fits, else the first one it fits.
std::optional<int> wearSlot(std::uint32_t equipMask, const std::vector<game::InventoryItem>& worn);

}  // namespace tcg::features
