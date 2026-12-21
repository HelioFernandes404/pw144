#include "features/hunting_grounds.h"
#include "game/mobs.h"

#include <catch_amalgamated.hpp>
#include <cstring>

using namespace tcg;
namespace me = game::monster_essence;

namespace {
template <typename T>
void put(std::vector<std::byte>& b, std::size_t off, T v) {
  std::memcpy(b.data() + off, &v, sizeof v);
}
void putName(std::vector<std::byte>& b, std::size_t off, std::u16string s) {
  std::memcpy(b.data() + off, s.data(), s.size() * 2);
}
// An elements.data-like image: some leading bytes, then count + records.
std::vector<std::byte> image(std::size_t lead, int count) {
  std::vector<std::byte> b(lead + 4 + me::stride * std::size_t(count) + 64);
  put<std::uint32_t>(b, lead, std::uint32_t(count));
  for (int i = 0; i < count; ++i) {
    std::size_t r = lead + 4 + me::stride * std::size_t(i);
    put<std::uint32_t>(b, r + me::id, 25000u + std::uint32_t(i));
    put<float>(b, r + me::size, 1.0f);
    put<std::int32_t>(b, r + me::level, 1 + i % 20);
    put<std::int32_t>(b, r + me::life, 29 + i);
    put<std::int32_t>(b, r + me::exp, 6 + i);
    put<std::uint32_t>(b, r + me::aggressive, i % 2);
    put<std::uint32_t>(b, r + me::strategy, std::uint32_t(i % 8));
    put<float>(b, r + me::attack_range, i % 8 == 1 ? 13.2f : 2.0f);
  }
  putName(b, lead + 4 + me::name, u"Caranguejo-Eremitão");
  return b;
}
}  // namespace

TEST_CASE("MONSTER_ESSENCE list is located by scanning when not at the known offset") {
  auto b = image(1234, 150);
  auto ms = game::parseMonsterEssence(b);
  REQUIRE(ms.size() == 150);
  CHECK(ms[0].tid == 25000u);
  CHECK(ms[0].name == "Caranguejo-Eremitão");
  CHECK(ms[0].hp == 29);
  CHECK(ms[1].aggressive);
  CHECK(ms[1].strategy == 1);  // ranged physical
  CHECK(ms[1].attackRange == 13.2f);
  CHECK(ms[2].attackRange == 2.0f);
  CHECK(ms[149].level == 1 + 149 % 20);
  CHECK(game::parseMonsterEssence(std::vector<std::byte>(5000)).empty());
}

TEST_CASE("coord_data.txt rows: tid map x y z, comments and headers skipped") {
  auto sp = game::parseCoordData("ID map x y z\r\n# c\r\n// c\r\n25080\tworld\t2474.5\t210\t-3474\r\n25080 a05 1 2 3\n");
  REQUIRE(sp.size() == 2);
  CHECK(sp[0].tid == 25080u);
  CHECK(sp[0].map == "world");
  CHECK(sp[0].x == 2474.5f);
  CHECK(sp[0].z == -3474.f);
  CHECK(sp[1].map == "a05");
}

TEST_CASE("Hunting Grounds cluster spawn points per mob type and flag elites") {
  game::MobData d;
  d.monsters = {{25080, "Caranguejo", 1, 29, 6, 4, 1, 2, false, ""},
                {25050, "Capitão", 1, 423, 23, 7, 1, 2, false, ""},
                {24900, "Peixe", 1, 36, 0, 0, 0, 0, false, ""}};
  d.spawns = {{25080, "world", 0, 0, 0},   {25080, "world", 30, 0, 0}, {25080, "world", 60, 0, 0}, {25080, "world", 500, 0, 0},
              {25050, "world", 10, 0, 10}, {24900, "world", 5, 0, 5},  {25080, "a05", 0, 0, 0}};
  auto gs = features::buildHuntingGrounds(d, {});
  REQUIRE(gs.size() == 3);  // critter (0 exp) dropped, instance ignored
  auto crab = std::find_if(gs.begin(), gs.end(), [](auto& g) { return g.id == "25080-1"; });
  REQUIRE(crab != gs.end());
  CHECK(crab->points.size() == 3);
  CHECK(crab->x == Catch::Approx(30));
  CHECK_FALSE(crab->elite);
  auto boss = std::find_if(gs.begin(), gs.end(), [](auto& g) { return g.tid == 25050u; });
  CHECK(boss->elite);
  CHECK(boss->single);
}

TEST_CASE("monster rank: HP against the median of the same level") {
  std::vector<game::MonsterTemplate> ms;
  for (std::uint32_t i = 0; i < 5; ++i) ms.push_back({100 + i, "mob", 10, 1000, 50, 0, 0, 0, false, ""});
  ms.push_back({200, "chefe de bando", 10, 3500, 300, 0, 0, 0, false, ""});
  ms.push_back({300, "Pahana", 10, 40000, 3000, 0, 0, 0, false, ""});
  auto r = game::rankMonsters(ms);
  CHECK(r.at(100) == game::MonsterRank::Normal);
  CHECK(r.at(200) == game::MonsterRank::Elite);
  CHECK(r.at(300) == game::MonsterRank::Boss);
}
