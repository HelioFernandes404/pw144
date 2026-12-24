#include "features/flight_shape.h"
#include "game/obstacles.h"
#include "game/terrain.h"

#include <catch_amalgamated.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#include <unistd.h>

using namespace tcg;
using features::Point2;

namespace {

// A .bmd with one box hull (the layout of re/notes/world-obstacles.md) after some mesh bytes.
struct Plane {
  float x, y, z, d;
};
std::vector<std::byte> model(const float (&lo)[3], const float (&hi)[3], const std::vector<Plane>& extra = {}) {
  std::string s = "MOXB";
  auto put = [&](auto v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
  put(0x10000002U);
  s += "mesh bytes of an odd length";
  for (int i = 0; i < 3; ++i) put((lo[i] + hi[i]) / 2);
  for (int i = 0; i < 3; ++i) put((hi[i] - lo[i]) / 2);
  for (float v : lo) put(v);
  for (float v : hi) put(v);
  std::vector<Plane> planes = {{-1, 0, 0, -lo[0]}, {1, 0, 0, hi[0]},   {0, -1, 0, -lo[1]},
                               {0, 1, 0, hi[1]},   {0, 0, -1, -lo[2]}, {0, 0, 1, hi[2]}};
  planes.insert(planes.end(), extra.begin(), extra.end());
  put(0U), put(static_cast<std::uint32_t>(planes.size()));
  for (const auto& p : planes) put(p.x), put(p.y), put(p.z), put(p.d), put(static_cast<std::uint8_t>(1));
  std::vector<std::byte> out(s.size());
  std::memcpy(out.data(), s.data(), s.size());
  return out;
}

constexpr float kNpcX = -771.05F, kNpcZ = -1287.52F;  // NPC 3285 (coord_data)

std::optional<float> flat(float, float) { return 200.0F; }
// A tower of 300 m around (100, 0), 20 m wide.
std::optional<float> tower(float x, float z) {
  return std::abs(x - 100) <= 10 && std::abs(z) <= 10 ? std::optional(300.0F) : std::nullopt;
}

features::FlightPlan planTo(const char* purpose, const platform::Vec3& goal) {
  features::FlightPlan p;
  p.purpose = purpose;
  p.goal = goal;
  return p;
}

}  // namespace

TEST_CASE("obstacles: a hull's planes give its top at each point") {
  // A box 10 m high whose roof slopes down toward +x: y <= 210 - x.
  const float r = 0.70710678F;
  auto hulls = game::parseModelHulls(model({0, 200, 0}, {10, 210, 10}, {{r, r, 0, 210 * r}}));
  REQUIRE(hulls.size() == 1);
  CHECK(hulls[0].planes.size() == 7);
  CHECK(hulls[0].top(0.5F, 5).value_or(0) == Catch::Approx(209.5).margin(0.01));
  CHECK(hulls[0].top(8, 5).value_or(0) == Catch::Approx(202).margin(0.01));
  CHECK_FALSE(hulls[0].top(11, 5));
  CHECK_FALSE(hulls[0].top(5, -1));
}

TEST_CASE("obstacles: malformed models have no hulls") {
  auto good = model({0, 200, 0}, {10, 210, 10});
  CHECK(game::parseModelHulls(std::span(good).first(good.size() - 1)).empty());  // cut in the planes
  CHECK(game::parseModelHulls({}).empty());
  good[0] = std::byte{'X'};
  CHECK(game::parseModelHulls(good).empty());
}

TEST_CASE("obstacles: the grid keeps the highest top, thin walls too, and round trips through its file") {
  game::ObstacleMap m;
  for (const auto& h : game::parseModelHulls(model({0, 200, 0}, {10, 210, 10}))) m.add(h);
  for (const auto& h : game::parseModelHulls(model({4, 200, 4}, {5, 230, 5}))) m.add(h);
  for (const auto& h : game::parseModelHulls(model({-100, 200, -50}, {-60, 205, -49.2F}))) m.add(h);  // 0.8 m thick
  CHECK(m.top(1, 1) == 210.0F);
  CHECK(m.top(4.5F, 4.5F) == 230.0F);
  CHECK(m.top(-80, -49.5F) == 205.0F);
  CHECK_FALSE(m.top(50, 50));
  CHECK_FALSE(m.top(1e9F, 0));

  auto path = std::filesystem::temp_directory_path() / ("tcg-obstacles-" + std::to_string(::getpid()) + ".bin");
  REQUIRE(m.save(path));
  auto back = game::ObstacleMap::load(path);
  REQUIRE(back);
  CHECK(back->covered() == m.covered());
  CHECK(back->top(4.5F, 4.5F) == 230.0F);
  std::filesystem::resize_file(path, std::filesystem::file_size(path) - 5);
  CHECK_FALSE(game::ObstacleMap::load(path));
  std::ofstream(path) << "nonsense";
  CHECK_FALSE(game::ObstacleMap::load(path));
  std::filesystem::remove(path);
  CHECK_FALSE(game::ObstacleMap::load(path));
}

TEST_CASE("obstacles: the solids give every floor, and the wall on a straight line") {
  game::HullMap m;
  auto add = [&](const float (&lo)[3], const float (&hi)[3]) {
    for (auto& h : game::parseModelHulls(model(lo, hi))) m.add(std::move(h));
  };
  add({0, 200, 0}, {20, 201, 20});      // floor
  add({0, 210, 0}, {20, 211, 20});      // deck
  add({0, 211, 0}, {20, 212, 20});      // touches the deck: one solid
  add({60, 200, -50}, {61, 220, 200});  // a wall over the edge of a block
  auto check = [](const game::HullMap& w) {
    auto l = w.levels(5, 5);
    REQUIRE(l.size() == 2);
    CHECK(l[0].top == Catch::Approx(201));
    CHECK(l[1].bottom == Catch::Approx(210));
    CHECK(l[1].top == Catch::Approx(212));
    CHECK(w.levels(40, 5).empty());
    CHECK(w.levels(1e9F, 0).empty());
    CHECK(w.hit({5, 205, 5}, {100, 205, 5}).value_or(0) == Catch::Approx(55));
    CHECK(w.hit({5, 205, 100}, {100, 205, 100}).value_or(0) == Catch::Approx(55));
    CHECK_FALSE(w.hit({5, 230, 5}, {100, 230, 5}));                          // over the wall
    CHECK_FALSE(w.hit({5, 205, 5}, {50, 205, 5}));                           // under the deck, before the wall
    CHECK(w.hit({5, 205, 5}, {5, 230, 5}).value_or(0) == Catch::Approx(5));  // straight up: the deck
  };
  check(m);
  auto path = std::filesystem::temp_directory_path() / ("tcg-solids-" + std::to_string(::getpid()) + ".bin");
  REQUIRE(m.save(path));
  auto back = game::HullMap::open(path);
  REQUIRE(back);
  check(*back);
  std::filesystem::resize_file(path, std::filesystem::file_size(path) - 5);
  CHECK_FALSE(game::HullMap::open(path));
  std::filesystem::remove(path);
  CHECK_FALSE(game::HullMap::open(path));
}

TEST_CASE("flight: round a tower when faster than over it, over it when not") {
  auto ground = features::withObstacles(flat, tower);
  CHECK(ground(100, 0) == 300.0F);
  CHECK(ground(0, 0) == 200.0F);
  features::AirCost cost;
  auto via = features::wayAround(ground, cost, {0, 0}, 225, {200, 0}, 200);
  REQUIRE(via);
  CHECK(via->x == Catch::Approx(100).margin(15));
  CHECK(std::abs(via->z) >= 30);
  CHECK(features::highestGround(ground, {0, 0}, *via) == 200);
  CHECK_FALSE(features::wayAround(flat, cost, {0, 0}, 225, {200, 0}, 200));
  int asked = 0;  // inside a tick, for every Mine: level ground must not be searched for a way round
  auto counted = [&](float, float) { return ++asked, std::optional(200.0F); };
  CHECK_FALSE(features::wayAround(counted, cost, {0, 0}, 225, {1000, 0}, 200));
  CHECK(asked < 1500);
  // A wall of 1 km: climbing is the only way.
  auto wall = features::withObstacles(
      flat, [](float x, float z) { return std::abs(x - 100) < 5 && std::abs(z) < 500 ? std::optional(240.0F) : std::nullopt; });
  CHECK_FALSE(features::wayAround(wall, cost, {0, 0}, 225, {200, 0}, 200));
}

TEST_CASE("flight: a goal under a roof is landed beside it, over every building on the way") {
  features::FlightShape shape{flat, tower, 64, 15};
  auto plan = planTo("tk", {100, 200, 0});
  features::shapeFlight(shape, plan, {0, 200, 0});
  CHECK_FALSE(tower(plan.goal.x, plan.goal.z));
  CHECK(std::hypot(plan.goal.x - 100, plan.goal.z) < 30);
  auto past = planTo("tk", {200, 200, 0});
  features::shapeFlight(shape, past, {0, 200, 0});
  CHECK(past.goal.x == 200);   // open there: lands where asked
  CHECK(past.cruiseY == 315);  // over the tower between
  auto clear = planTo("tk", {0, 200, 200});
  features::shapeFlight(shape, clear, {0, 200, 0});
  CHECK(clear.cruiseY == 264);  // the usual height
  auto stays = planTo("route", {100, 200, 0});
  stays.landAtEnd = false;
  features::shapeFlight(shape, stays, {0, 200, 0});
  CHECK(stays.goal.x == 100);  // it does not land: only the height counts
}

TEST_CASE("flight: a height the caller chose is raised with clearM, and left alone without it") {
  features::FlightShape shape{flat, tower, 64, 15};
  auto quest = planTo("quest", {200, 200, 0});
  quest.cruiseY = 245, quest.clearM = 22;
  features::shapeFlight(shape, quest, {0, 200, 0});
  CHECK(quest.cruiseY == 322);
  auto hop = planTo("tk", {100, 200, 0});  // level with the floor of an NPC under a roof
  hop.cruiseY = 205;
  features::shapeFlight(shape, hop, {0, 200, 0});
  CHECK(hop.cruiseY == 205);
  CHECK(hop.goal.x == 100);
  auto off = planTo("quest", {100, 200, 0});  // no building map
  features::shapeFlight({flat, {}, 64, 15}, off, {0, 200, 0});
  CHECK(off.cruiseY == 0);
}

TEST_CASE("flight: the takeoff is from the shore, or from open sky") {
  // Water at 216 for x < 50, then a beach at 219 (a cliff of 40 m on the south side).
  auto coast = [](float x, float z) { return std::optional(x < 50 ? 216.0F : z > 0 ? 219.0F : 260.0F); };
  auto s = features::launchSpot({coast, {}, 64, 15}, {0, 216, 0}, {-500, 216, 0}, true);
  REQUIRE(s);
  CHECK(std::string(s->reason) == "water");
  CHECK(coast(s->at.x, s->at.z) == 219.0F);
  CHECK_FALSE(features::launchSpot({coast, {}, 64, 15}, {60, 219, 20}, {-500, 216, 0}, false));  // on land, open sky
  auto sea = [](float, float) { return std::optional(216.0F); };
  CHECK_FALSE(features::launchSpot({sea, {}, 64, 15}, {0, 216, 0}, {500, 216, 0}, true));  // no shore in reach

  auto out = features::launchSpot({flat, tower, 64, 15}, {100, 200, 0}, {500, 200, 0}, false);
  REQUIRE(out);
  CHECK(std::string(out->reason) == "roof");
  CHECK_FALSE(tower(out->at.x, out->at.z));
  CHECK_FALSE(features::launchSpot({flat, tower, 64, 15}, {100, 300, 0}, {500, 200, 0}, false));  // on the roof
}

TEST_CASE("real building map: the places seen live, and the cost of a flight's lookups") {
  std::filesystem::path root = TCG_SOURCE_DIR;
  auto file = root / "runs" / "shared" / "obstacles-world.bin";
  auto maps = root / "The Classic PW 1.4.4" / "maps" / "world";
  if (!std::filesystem::exists(file) || !std::filesystem::exists(maps)) SKIP("no building map or Client install");
  auto map = game::ObstacleMap::load(file);
  REQUIRE(map);
  game::Terrain terrain(maps);
  features::FlightShape shape{[&](float x, float z) -> std::optional<float> {
                                auto h = terrain.height(x, z);
                                return h ? std::optional(std::max(*h, 216.0F)) : std::nullopt;
                              },
                              [&](float x, float z) { return map->top(x, z); }, 64, 15};
  auto ms = [](const std::function<void()>& f) {
    auto t = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
  };
  auto roof = map->top(-746.7F, -1257.9F).value_or(0);  // probed live at 287.7; a cell keeps its highest point
  CHECK(roof >= 287.6F);
  CHECK(roof < 293);
  // Conservative: a probe from above saw open ground at 219.5 here.
  CHECK(map->top(-746, -1322).value_or(0) == Catch::Approx(234).margin(1));

  // NPC 3285: height 222, inside a building.
  features::Point2 npc{kNpcX, kNpcZ};
  auto plan = planTo("quest", {kNpcX, 222, kNpcZ});
  plan.clearM = 22, plan.cruiseY = 300;
  platform::Vec3 from{-1187, 270, -1206};
  double cost = ms([&] { features::shapeFlight(shape, plan, from); });  // nothing in memory yet
  INFO("first flight " << cost << " ms; goal " << plan.goal.x << " " << plan.goal.z << " y " << plan.cruiseY);
  CHECK(map->top(kNpcX, kNpcZ).value_or(0) > 226);
  CHECK(features::openGround(shape.ground, shape.obstacles, {plan.goal.x, plan.goal.z}));
  CHECK(std::hypot(plan.goal.x - npc.x, plan.goal.z - npc.z) <= 82);
  CHECK(cost < 200);
  // 5 km over ground nobody read yet, then again.
  auto far = planTo("quest", {2500, 220, -3000});
  far.clearM = 22;
  double cold = ms([&] { features::shapeFlight(shape, far, {-1700, 220, 100}); });
  double warm = ms([&] { features::shapeFlight(shape, far, {-1700, 220, 100}); });
  double leave = ms([&] { CHECK(features::launchSpot(shape, {kNpcX, 222, kNpcZ}, {0, 220, 0}, false)); });
  double swim = ms([&] { features::launchSpot(shape, {0, 216, 0}, {500, 220, 0}, true); });
  INFO("5 km: " << cold << " ms, again " << warm << "; roof " << leave << ", shore " << swim);
  CHECK(cold < 200);
  CHECK(warm < 50);
  CHECK(leave < 200);
  CHECK(swim < 200);
}
