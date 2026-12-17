#pragma once
#include "game/mines_catalog.h"  // generated

#include <optional>
#include <string_view>

namespace tcg::game {

const MineInfo* findMine(std::uint32_t tid);
std::string_view categoryName(MineCategory c);  // "wood", "metal", ...
std::optional<MineCategory> parseCategory(std::string_view s);
// Categories a Route may gather (excludes Other).
bool isGatherable(MineCategory c);

}  // namespace tcg::game
