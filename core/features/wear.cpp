#include "features/wear.h"

#include <algorithm>

namespace tcg::features {

std::vector<std::string> wearBlocks(const game::ItemInfo& i, const game::Character& c) {
  std::vector<std::string> out;
  auto need = [&](const char* what, int wanted, int has) {
    if (has < wanted) out.emplace_back(what);
  };
  need("level", i.level, c.level);
  need("str", i.str, c.str);
  need("agi", i.agi, c.agi);
  need("int", i.intel, c.intel);
  need("vit", i.vit, c.vit);
  if (c.classId >= 0 && c.classId < 32 && !(i.classMask >> c.classId & 1)) out.emplace_back("class");
  return out;
}

std::optional<int> wearSlot(std::uint32_t mask, const std::vector<game::InventoryItem>& worn) {
  std::optional<int> first;
  for (int s = 0; s < 32; ++s) {
    if (!(mask >> s & 1)) continue;
    if (!first) first = s;
    if (std::none_of(worn.begin(), worn.end(), [s](const auto& i) { return i.slot == s; })) return s;
  }
  return first;
}

}  // namespace tcg::features
