#pragma once
// Selling to a player booth's wanted list (re/notes/booth.md). Pure: unit-tested.
#include "game/reader.h"

#include <cstdint>
#include <optional>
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

struct BoothBuy {
  int boothSlot = 0, count = 0, price = 0;  // price per unit
};
// The cheapest stack of tid on sale at up to maxPrice a unit that holds count of them, with the money for all: count or nothing.
std::optional<BoothBuy> planBoothBuy(const game::Booth& booth, std::uint32_t tid, int count, int maxPrice, std::int64_t money);

}  // namespace tcg::features
