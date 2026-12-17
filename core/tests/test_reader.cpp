#include "fixture.h"
#include "game/reader.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

TEST_CASE("GameReader reads host, action and Mines from the object graph") {
  test::WorldFixture w;
  w.setPosition(2335, 120, -3060);
  w.setMines({{0xc0101801, 3079, 2340, 121, -3062}, {0xc0101802, 3074, 2400, 118, -3048}, {0xc0101803, 999999, 0, 0, 0}});
  game::GameReader r(w.mem);
  auto host = r.host();
  REQUIRE(host);
  CHECK(host->position.x == 2335.0f);
  auto mines = r.mines(*host);
  REQUIRE(mines);
  REQUIRE(mines->size() == 2);  // unknown tid ignored
  for (auto& m : *mines) CHECK(m.info != nullptr);

  w.setAction(offsets::constants::action_id::gather, true, 3079);
  auto a = r.action(*host);
  REQUIRE(a);
  CHECK(a->kind == game::ActionKind::Gathering);
  CHECK(a->gatherTid == 3079u);
  w.setAction(offsets::constants::action_id::move, false);
  CHECK(r.action(*host)->kind == game::ActionKind::Moving);
}

TEST_CASE("GameReader refuses a wrong vtable and cyclic tables") {
  test::WorldFixture w;
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost, 0x12345678);
  CHECK_FALSE(game::GameReader(w.mem).host());

  test::WorldFixture c;
  c.setMines({{1, 3079, 0, 0, 0}});
  // node points to itself
  std::uint32_t node = *c.mem.u32(test::WorldFixture::kBuckets + 4 * 1);
  c.mem.put<std::uint32_t>(node, node);
  game::GameReader r(c.mem);
  CHECK_FALSE(r.mines(*r.host()));
}

TEST_CASE("Mine catalog maps groups to categories") {
  REQUIRE(game::findMine(3074));
  CHECK(game::findMine(3074)->category == game::MineCategory::Wood);
  CHECK(game::findMine(3079)->category == game::MineCategory::Metal);
  CHECK(game::parseCategory("herb") == game::MineCategory::Herb);
  CHECK_FALSE(game::parseCategory("chest"));
}
