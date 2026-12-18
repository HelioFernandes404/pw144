#pragma once
// Market search results (TC144 busca, "Procurar nas lojas"; re/notes/market-search.md).
#include "game/offsets.h"
#include "platform/memory.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tcg::game {

struct MarketOffer {
  std::uint32_t owner = 0, tid = 0;
  float x = 0, y = 0, z = 0;
  std::int64_t price = 0;
  int units = 0;
  std::string shop;  // UTF-8
};

struct MarketResults {
  int mode = 0;   // 1 selling, 2 buying
  int state = 0;  // 2 stored, 5 failed
  int seq = 0;
  std::vector<MarketOffer> offers;
};

// nullopt when the globals are unreadable.
std::optional<MarketResults> readMarketResults(const platform::Memory& m);

// Offers for these items, best first: the highest price when buying (mode 2), else the lowest.
std::vector<MarketOffer> bestOffers(std::vector<MarketOffer> offers, int mode, const std::vector<std::uint32_t>& tids);

}  // namespace tcg::game
