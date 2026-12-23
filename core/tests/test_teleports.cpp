#include "game/teleports.h"

#include <catch_amalgamated.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace tcg;

namespace {
// A at (0,0) sends to waypoint 20 at (1000,0); B there sends to waypoint 30 at (5000,0).
game::TeleportNetwork net() {
  std::vector<game::Teleporter> t{{1, 0, 10, {{20, 200, 1, 0}, {99, 100, 1, 1}}}, {2, 1000, 10, {{30, 1000, 1, 0}}}};
  std::vector<game::Waypoint> w{{20, 1000, 0, 0}, {30, 5000, 0, 0}, {99, -3000, 0, 0}};
  return {t, w};
}
game::TeleportLimits all() { return {{20, 30, 99}, 100000, 50, {}}; }
}  // namespace

TEST_CASE("teleport route: two hops when the goal is far, none when walking is cheaper") {
  auto n = net();
  auto r = n.plan(0, 0, 5000, 100, all());
  REQUIRE(r);
  REQUIRE(r->hops.size() == 2);
  CHECK(r->hops[0].tid == 1);
  CHECK(r->hops[0].index == 0);
  CHECK(r->hops[1].tid == 2);
  CHECK(r->hops[1].waypoint == 30);
  CHECK(r->fee == 1200);
  CHECK(r->costM < r->walkM);
  CHECK_FALSE(n.plan(0, 0, 200, 0, all()));  // near: walk
}

TEST_CASE("teleport route: only activated, affordable and not blocked waypoints") {
  auto n = net();
  auto l = all();
  l.activated = {20};  // 30 not activated: one hop to 20, then walk
  auto r = n.plan(0, 0, 5000, 0, l);
  REQUIRE(r);
  CHECK(r->hops.size() == 1);
  l = all();
  l.money = 500;  // the second hop costs 1000
  r = n.plan(0, 0, 5000, 0, l);
  REQUIRE(r);
  CHECK(r->hops.size() == 1);
  l = all();
  l.blocked = {{1, 20}};  // walks to B instead
  r = n.plan(0, 0, 5000, 0, l);
  REQUIRE(r);
  CHECK(r->hops.size() == 1);
  CHECK(r->hops[0].tid == 2);
}

TEST_CASE("world_targets.txt: UTF-16 rows, world 1 only") {
  std::string ascii = "3501\t\"Cidade\"\t1\t\"-1479.5,255.6,988.4\"\t20\r\n9011\t\"Lake\"\t137\t\"1,2,3\"\t-1\r\n";
  std::string u16 = "\xff\xfe";
  for (char c : ascii) u16 += c, u16 += '\0';
  auto w = game::parseWorldTargets(u16);
  REQUIRE(w.size() == 1);
  CHECK(w[0].id == 3501);
  CHECK(w[0].name == "Cidade");
  CHECK(w[0].x == Catch::Approx(-1479.5));
  CHECK(w[0].z == Catch::Approx(988.4));
}

TEST_CASE("real data: Kergan's index 5 is 4301; from Ponte Quebrada the far ground starts at the village teleporter") {
  auto root = std::filesystem::path(TCG_SOURCE_DIR);
  auto wt = root / "The Classic PW 1.4.4" / "maps" / "world" / "world_targets.txt";
  if (!std::filesystem::exists(wt)) SKIP("Client install not present");
  auto n = game::loadTeleportNetwork(root / "re" / "data" / "teleporters.json", wt);
  CHECK(n.teleporters().size() > 40);
  const game::Teleporter* kergan = nullptr;
  for (const auto& t : n.teleporters())
    if (t.tid == 2202) kergan = &t;
  REQUIRE(kergan);
  REQUIRE(kergan->dests.size() > 5);
  CHECK(kergan->dests[5].waypoint == 4301);  // live 2026-12-19: transmit 5 landed at Vila da Ponte Quebrada
  game::TeleportLimits l;
  for (const auto& t : n.teleporters())
    for (const auto& d : t.dests) l.activated.push_back(static_cast<std::uint16_t>(d.waypoint));
  l.money = 12152;
  l.level = 13;
  auto r = n.plan(-1704, 98, 2895, -3065, l);
  REQUIRE(r);
  CHECK(r->hops.front().tid != 2202);  // starts at the village teleporter, not by walking to Kergan
  CHECK(r->hops.size() >= 2);
  CHECK(r->costM < 1500);
  CHECK(r->walkM > 5000);
}
