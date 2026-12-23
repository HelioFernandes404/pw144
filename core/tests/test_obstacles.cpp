#include "features/flight_shape.h"
#include "game/obstacles.h"

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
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
