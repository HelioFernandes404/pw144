#include "features/booth.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

TEST_CASE("planBoothSale fills each wanted entry from our stacks, never a stack twice") {
  game::Booth b;
  b.buying = {{3, 808, 100, 7075}, {4, 803, 100, 7075}, {5, 802, 5, 6990}, {6, 802, 10, 6990}};
  std::vector<game::InventoryItem> pack{{2, 808, 30}, {7, 808, 4}, {9, 803, 31}, {11, 802, 9}, {12, 1, 5}};
  auto all = features::planBoothSale(b, pack, {});
  REQUIRE(all.size() == 5);
  CHECK(all[0].packSlot == 2);
  CHECK(all[0].count == 30);
  CHECK(all[1].packSlot == 7);
  CHECK(all[1].boothSlot == 3);
  CHECK(all[2].count == 31);
  CHECK(all[3].boothSlot == 5);  // 802: the first wanted entry takes 5 ...
  CHECK(all[3].count == 5);
  CHECK(all[4].boothSlot == 6);  // ... the rest of that stack goes to the second
  CHECK(all[4].count == 4);
  auto only = features::planBoothSale(b, pack, {803});
  REQUIRE(only.size() == 1);
  CHECK(only[0].tid == 803);
  b.buying[1].count = 10;  // the booth wants fewer than we have
  CHECK(features::planBoothSale(b, pack, {803})[0].count == 10);
}

TEST_CASE("planBoothBuy: the cheapest stack within the price, the stock and the money") {
  game::Booth b;
  b.selling = {{0, 5639, 300, 990}, {1, 5639, 4, 970}, {2, 11208, 9, 500}, {3, 5639, 50, 0}};
  auto cheap = features::planBoothBuy(b, 5639, 4, 1000, 1'000'000);
  REQUIRE(cheap);
  CHECK(cheap->boothSlot == 1);
  CHECK(cheap->count == 4);
  CHECK(features::planBoothBuy(b, 5639, 10, 1000, 1'000'000)->boothSlot == 0);  // the cheaper stack holds 4
  CHECK(cheap->price == 970);
  CHECK_FALSE(features::planBoothBuy(b, 5639, 3, 980, 2000));        // the money of two
  CHECK_FALSE(features::planBoothBuy(b, 5639, 10, 900, 1'000'000));  // too dear
  CHECK_FALSE(features::planBoothBuy(b, 5639, 10, 1000, 500));
  CHECK_FALSE(features::planBoothBuy(b, 77, 10, 1000, 1'000'000));
  CHECK_FALSE(features::planBoothBuy(b, 5639, 0, 1000, 1'000'000));
}
