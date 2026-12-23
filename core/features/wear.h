#pragma once
// Whether the character may wear an item, and where it goes: the Client's own rules (0x5062e0,
// 0x500280; re/notes/items.md).
#include "game/items.h"
#include "game/reader.h"

#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

// What is missing: "level", "str", "agi", "int", "vit", "class". Empty: it can be worn.
std::vector<std::string> wearBlocks(const game::ItemInfo& item, const game::Character& c);
// The equipment slot it takes: the first free one it fits, else the first one it fits.
std::optional<int> wearSlot(std::uint32_t equipMask, const std::vector<game::InventoryItem>& worn);

}  // namespace tcg::features
