#include "features/wear.h"
#include "game/items.h"
#include "game/shops.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <filesystem>

using namespace tcg;

TEST_CASE("wear: level, attributes and class, as the Client checks them") {
  game::ItemInfo staff{"Roda", 2400, 1, 1 << 7, 8, 7, 0, 16, 0};
  game::Character c;
  c.level = 15, c.str = 10, c.agi = 5, c.intel = 62, c.vit = 5, c.classId = 7;
  CHECK(features::wearBlocks(staff, c).empty());
  c.level = 7, c.intel = 15, c.classId = 5;
  CHECK(features::wearBlocks(staff, c) == std::vector<std::string>{"level", "int", "class"});
}

TEST_CASE("wear: the first free slot it fits, else the first one") {
  constexpr std::uint32_t kRing = 1 << 9 | 1 << 10;
  CHECK(features::wearSlot(kRing, {}) == 9);
  CHECK(features::wearSlot(kRing, {{9, 1, 1}}) == 10);
  CHECK(features::wearSlot(kRing, {{9, 1, 1}, {10, 1, 1}}) == 9);
  CHECK_FALSE(features::wearSlot(0, {}));
}

TEST_CASE("real elements.data: names, shop prices, slots and requirements (live 2026-12-22, account 4)") {
  auto root = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4";
  if (!std::filesystem::exists(root / "data" / "elements.data")) SKIP("Client install not present");
  auto items = game::loadItems(root);
  CHECK(items.size() > 7000);
  const auto& orb = items.at(12837);
  CHECK(orb.name == "☆Roda de Gelo Azulada");
  CHECK(orb.price == 2400);
  CHECK(orb.equipMask == 1);
  CHECK(orb.level == 8);
  CHECK(orb.intel == 16);
  CHECK(items.at(12516).equipMask == 1 << 1);  // head
  CHECK(items.at(12589).equipMask == 1 << 2);  // necklace
  CHECK(items.at(12589).price == 535);
  CHECK(items.at(12519).equipMask == 1 << 4);  // chest
  CHECK(items.at(12522).equipMask == 1 << 6);
  CHECK(items.at(12525).equipMask == 1 << 7);
  CHECK(items.at(12534).equipMask == 1 << 8);
  CHECK(items.at(12534).price == 1250);
  CHECK(items.at(36092).price == 4760);
  CHECK(items.at(1231).price == 150);
  CHECK(items.at(36092).equipMask == 0);
  CHECK(items.at(8796).name == "Água Fresca");
  CHECK(items.at(8796).price == 50);  // +0x158 goes to the item's shop price, 0x572c3f
  CHECK(items.at(9757).price == 200);
  CHECK(items.at(59027).name == "Cavalo Inicial");
  auto hatchers = game::loadHatchers(root);
  CHECK(hatchers.size() == 10);
  CHECK(std::count(hatchers.begin(), hatchers.end(), 9762U) == 1);
}

TEST_CASE("amulet: another one of the bag is put on only when the place is empty") {
  std::vector<game::InventoryItem> bag{{0, 26645, 1}, {4, 27071, 1}};
  auto hp = features::spareAmulet({{12, 24415, 1}, {21, 27071, 1}}, bag);
  REQUIRE(hp);
  CHECK(hp->bagSlot == 0);
  CHECK(hp->place == 20);
  auto mp = features::spareAmulet({{20, 26645, 1}}, bag);
  REQUIRE(mp);
  CHECK(mp->bagSlot == 4);
  CHECK_FALSE(features::spareAmulet({{20, 26645, 1}, {21, 27071, 1}}, bag));
  CHECK_FALSE(features::spareAmulet({{21, 27071, 1}}, {}));
}
