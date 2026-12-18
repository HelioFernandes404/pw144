#include "fixture.h"
#include "game/market.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

TEST_CASE("market results: vector of 0x24-byte offers, best buyer first") {
  test::WorldFixture w;
  namespace g = offsets::globals;
  namespace k = offsets::constants::market;
  for (auto a : {g::market_results_begin, g::market_mode, g::market_seq, g::market_state}) w.zero(a & ~0xfffu, 0x1000);
  constexpr std::uint32_t kVec = 0x3000000, kName = 0x3001000;
  w.zero(kVec, 0x1000);
  w.zero(kName, 0x100);
  w.mem.put<std::uint32_t>(g::market_results_begin, kVec);
  w.mem.put<std::uint32_t>(g::market_results_end, kVec + 3 * k::result_size);
  w.mem.put<std::uint32_t>(g::market_mode, 2);
  w.mem.put<std::int32_t>(g::market_state, 2);
  w.mem.put<std::uint8_t>(g::market_seq, 9);
  auto offer = [&](int i, std::uint32_t owner, std::uint32_t tid, int price, int units) {
    std::uint32_t e = kVec + static_cast<std::uint32_t>(i) * k::result_size;
    w.mem.put<std::uint32_t>(e + k::owner, owner);
    w.mem.put<float>(e + k::x, 1309.0F);
    w.mem.put<float>(e + k::z, 1087.0F);
    w.mem.put<std::uint32_t>(e + k::tid, tid);
    w.mem.put<std::int32_t>(e + k::price, price);
    w.mem.put<std::int32_t>(e + k::units, units);
  };
  offer(0, 508304, 800, 200, 999);
  offer(1, 196000, 800, 1400, 50);
  offer(2, 1, 801, 5000, 1);
  w.mem.put<std::uint32_t>(kVec + k::result_size + k::name, kName);
  const char16_t name[] = u"C/V> Mat";
  for (std::size_t i = 0; i < 8; ++i) w.mem.put<char16_t>(kName + 2 * i, name[i]);
  auto r = game::readMarketResults(w.mem);
  REQUIRE(r);
  CHECK(r->mode == 2);
  CHECK(r->state == 2);
  REQUIRE(r->offers.size() == 3);
  CHECK(r->offers[1].shop == "C/V> Mat");
  CHECK(r->offers[1].x == 1309.0F);
  auto best = game::bestOffers(r->offers, 2, {800});
  REQUIRE(best.size() == 2);
  CHECK(best[0].price == 1400);
  CHECK(best[0].owner == 196000u);
  CHECK(game::bestOffers(r->offers, 1, {800})[0].price == 200);  // selling: cheapest first
}
