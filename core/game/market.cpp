#include "game/market.h"

#include "game/mobs.h"

#include <algorithm>
#include <array>

namespace tcg::game {

namespace g = offsets::globals;
namespace k = offsets::constants::market;

std::optional<MarketResults> readMarketResults(const platform::Memory& m) {
  auto begin = m.u32(g::market_results_begin);
  auto end = m.u32(g::market_results_end);
  auto mode = m.u32(g::market_mode);
  auto state = m.get<std::int32_t>(g::market_state);
  auto seq = m.get<std::uint8_t>(g::market_seq);
  if (!begin || !end || !mode || !state || !seq || *end < *begin) return std::nullopt;
  MarketResults r{static_cast<int>(*mode), *state, *seq, {}};
  std::uint32_t n = std::min<std::uint32_t>((*end - *begin) / k::result_size, 4096);
  for (std::uint32_t i = 0; i < n; ++i) {
    std::uint32_t e = *begin + i * k::result_size;
    MarketOffer o;
    auto owner = m.u32(e + k::owner);
    auto tid = m.u32(e + k::tid);
    auto price = m.get<std::int32_t>(e + k::price);
    auto units = m.get<std::int32_t>(e + k::units);
    auto pos = m.get<std::array<float, 3>>(e + k::x);
    if (!owner || !tid || !price || !units || !pos) return std::nullopt;
    o.owner = *owner;
    o.tid = *tid;
    o.price = *price;
    o.units = *units;
    o.x = (*pos)[0];
    o.y = (*pos)[1];
    o.z = (*pos)[2];
    if (auto name = m.u32(e + k::name); name && *name) {
      std::array<std::byte, 128> buf{};
      if (m.read(*name, buf)) {
        std::size_t len = 0;
        while (len + 1 < buf.size() && (buf[len] != std::byte{0} || buf[len + 1] != std::byte{0})) len += 2;
        o.shop = utf16leToUtf8(std::span(buf.data(), len));
      }
    }
    r.offers.push_back(std::move(o));
  }
  return r;
}

std::vector<MarketOffer> bestOffers(std::vector<MarketOffer> offers, int mode, const std::vector<std::uint32_t>& tids) {
  if (!tids.empty())
    std::erase_if(offers, [&](const MarketOffer& o) { return std::find(tids.begin(), tids.end(), o.tid) == tids.end(); });
  std::stable_sort(offers.begin(), offers.end(), [mode](const MarketOffer& a, const MarketOffer& b) {
    return mode == 2 ? a.price > b.price : a.price < b.price;
  });
  return offers;
}

}  // namespace tcg::game
