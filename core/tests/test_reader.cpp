#include "fixture.h"
#include "game/map_mines.h"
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

TEST_CASE("GameReader reads vitals and inventory space") {
  using test::WorldFixture;
  WorldFixture w;
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_hp, 250);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::max_hp, 281);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_mp, 204);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::max_mp, 204);
  game::GameReader r(w.mem);
  auto v = r.vitals(*r.host());
  REQUIRE(v);
  CHECK(v->hp == 250);
  CHECK(v->maxHp == 281);
  CHECK_FALSE(v->dead);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + 0x764, 0x80);
  CHECK(r.vitals(*r.host())->dead);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_hp, 999);  // > max: layout changed
  CHECK_FALSE(r.vitals(*r.host()));

  constexpr std::uint32_t kPack = 0x2300000, kItems = 0x2301000;
  w.zero(kPack, 0x100);
  w.zero(kItems, 0x100);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + 0xf98, kPack);
  w.mem.put<std::uint32_t>(kPack, 0xdf0444);
  w.mem.put<std::uint32_t>(kPack + 0x0c, kItems);
  w.mem.put<std::int32_t>(kPack + 0x10, 4);
  w.mem.put<std::uint32_t>(kItems + 4, 0x2400000);
  auto inv = r.inventory(*r.host());
  REQUIRE(inv);
  CHECK(inv->capacity == 4);
  CHECK(inv->free == 3);
}

TEST_CASE("readMapMines decodes the server's map Mine list") {
  using test::WorldFixture;
  WorldFixture w;
  namespace g = offsets::globals;
  w.zero(g::map_mine_types & ~0xfffu, 0x1000);
  w.zero(g::map_mines_valid & ~0xfffu, 0x1000);
  w.zero(g::map_mine_type_count & ~0xfffu, 0x1000);
  w.zero(g::map_mines_last_request_ms & ~0xfffu, 0x1000);
  w.mem.put<std::uint8_t>(g::map_mines_valid, 1);
  w.mem.put<std::uint32_t>(g::map_mines_world_id, 7);
  w.mem.put<std::int32_t>(g::map_mines_count, 2);
  w.mem.put<std::int32_t>(g::map_mine_type_count, 2);
  w.mem.put<std::uint32_t>(g::map_mine_types + 0x18, 3079);
  w.mem.put<std::int16_t>(g::map_mines_entries, 2336);
  w.mem.put<std::int16_t>(g::map_mines_entries + 2, -3130);
  w.mem.put<std::int16_t>(g::map_mines_entries + 4, 1);
  w.mem.put<std::int32_t>(g::map_mines_entries + 0xc + 8, 123456);
  w.mem.put<std::uint32_t>(WorldFixture::kWorld + offsets::world::world_id, 7);
  auto mm = game::readMapMines(w.mem, WorldFixture::kWorld);
  REQUIRE(mm);
  CHECK(mm->valid);
  CHECK(mm->worldId == mm->currentWorld);
  REQUIRE(mm->mines.size() == 2);
  CHECK(mm->mines[0].x == 2336);
  CHECK(mm->mines[0].tid == 3079u);
  CHECK(mm->mines[1].deadlineMs == 123456);
}
