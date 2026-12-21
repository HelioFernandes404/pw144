#pragma once
// Selling to a player booth's wanted list (re/notes/booth.md). Pure: unit-tested.
#include "game/reader.h"

#include <cstdint>
#include <set>
#include <vector>

namespace tcg::features {

struct BoothSale {
  std::uint32_t tid = 0;
  int boothSlot = 0;  // the wanted entry's slot (origin)
  int packSlot = 0;   // our main pack slot
  int count = 0;
  int price = 0;  // per unit, as the booth shows it
};

// What to sell: for each wanted entry (tid in `only`, or any when empty), take our pack stacks of
// that tid until the wanted count is met. A stack is never sold twice.
std::vector<BoothSale> planBoothSale(const game::Booth& booth, const std::vector<game::InventoryItem>& pack,
                                     const std::set<std::uint32_t>& only);

}  // namespace tcg::features
