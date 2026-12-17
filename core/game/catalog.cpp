#include "game/catalog.h"

namespace tcg::game {

const MineInfo* findMine(std::uint32_t tid) {
  for (auto& m : kMineCatalog)
    if (m.tid == tid) return &m;
  return nullptr;
}

std::string_view categoryName(MineCategory c) {
  switch (c) {
    case MineCategory::Wood: return "wood";
    case MineCategory::Metal: return "metal";
    case MineCategory::Stone: return "stone";
    case MineCategory::Energy: return "energy";
    case MineCategory::Herb: return "herb";
    case MineCategory::Other: return "other";
  }
  return "other";
}

std::optional<MineCategory> parseCategory(std::string_view s) {
  for (auto c : {MineCategory::Wood, MineCategory::Metal, MineCategory::Stone, MineCategory::Energy, MineCategory::Herb})
    if (categoryName(c) == s) return c;
  return std::nullopt;
}

bool isGatherable(MineCategory c) { return c != MineCategory::Other; }

}  // namespace tcg::game
