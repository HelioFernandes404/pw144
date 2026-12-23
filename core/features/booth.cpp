#include "features/booth.h"

#include <algorithm>
#include <map>

namespace tcg::features {

std::vector<BoothSale> planBoothSale(const game::Booth& booth, const std::vector<game::InventoryItem>& pack,
                                     const std::set<std::uint32_t>& only) {
  std::map<int, int> left;  // pack slot -> units not planned yet
  for (const auto& p : pack) left[p.slot] = p.count;
  std::vector<BoothSale> out;
  for (const auto& want : booth.buying) {
    if (!only.empty() && !only.contains(want.tid)) continue;
    int need = want.count;
    for (const auto& p : pack) {
      if (need <= 0) break;
      if (p.tid != want.tid || left[p.slot] <= 0) continue;
      int n = std::min(need, left[p.slot]);
      out.push_back({want.tid, want.slot, p.slot, n, want.price});
      left[p.slot] -= n;
      need -= n;
    }
  }
  return out;
}

std::optional<BoothBuy> planBoothBuy(const game::Booth& booth, std::uint32_t tid, int count, int maxPrice, std::int64_t money) {
  std::optional<BoothBuy> best;
  for (const auto& i : booth.selling) {
    if (i.tid != tid || i.price <= 0 || i.price > maxPrice || (best && i.price >= best->price)) continue;
    int n = static_cast<int>(std::min<std::int64_t>({count, i.count, money / i.price}));
    if (n > 0) best = BoothBuy{i.slot, n, i.price};
  }
  return best;
}

}  // namespace tcg::features
