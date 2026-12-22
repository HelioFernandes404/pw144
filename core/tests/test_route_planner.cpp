#include "features/route_planner.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::MapCandidate;

namespace {
const game::MineInfo* info(std::uint32_t tid) { return game::findMine(tid); }
features::PlannerConfig cfg() {
  features::PlannerConfig c;
  c.area = {{0, 0}, {100, 0}, {100, 100}, {0, 100}};
  c.categories = {game::MineCategory::Wood, game::MineCategory::Metal, game::MineCategory::Herb};
  return c;
}
}  // namespace

TEST_CASE("polygon containment") {
  std::vector<features::Point2> tri = {{0, 0}, {10, 0}, {0, 10}};
  CHECK(features::insidePolygon(tri, {2, 2}));
  CHECK_FALSE(features::insidePolygon(tri, {8, 8}));
  CHECK_FALSE(features::insidePolygon(tri, {-1, 1}));
}

TEST_CASE("planner prefers the best available Mine per second, never waits when one is available") {
  auto c = cfg();
  std::vector<MapCandidate> list = {
      {10, 10, 3074, info(3074), 0},     // wood, available, ~14 m
      {90, 90, 3079, info(3079), 0},     // metal, available, ~127 m
      {5, 5, 3103, info(3103), 20'000},  // herb, respawning in 20 s, ~7 m
      {500, 500, 3074, info(3074), 0},   // outside the Area
  };
  auto p = features::planNext(c, {0, 0}, list, {});
  REQUIRE(p);
  CHECK(p->available);
  CHECK(p->mine.tid == 3074);
  CHECK(p->availableCount == 2);

  c.weights[game::MineCategory::Metal] = 20;  // metal worth far more: walks further for it
  p = features::planNext(c, {0, 0}, list, {});
  REQUIRE(p);
  CHECK(p->mine.tid == 3079);

  c.weights[game::MineCategory::Wood] = 0;  // weight 0 excludes the category
  c.weights[game::MineCategory::Metal] = 1;
  p = features::planNext(c, {0, 0}, list, {});
  REQUIRE(p);
  CHECK(p->mine.tid == 3079);
}

TEST_CASE("planner goes to the Mine that respawns first when none is available") {
  auto c = cfg();
  std::vector<MapCandidate> list = {
      {10, 10, 3074, info(3074), 90'000},
      {80, 80, 3079, info(3079), 15'000},
      {20, 20, 3103, info(3103), 0},
  };
  std::set<features::MapKey> excluded = {{20, 20, 3103}};  // the available one is known gone
  auto p = features::planNext(c, {0, 0}, list, excluded);
  REQUIRE(p);
  CHECK_FALSE(p->available);
  CHECK(p->mine.tid == 3079);
  CHECK(p->availableCount == 0);
  CHECK_FALSE(features::planNext(c, {0, 0}, {}, {}));
}

TEST_CASE("planner gathers only the listed Mine types when mines is set") {
  auto c = cfg();
  c.mineTids = {3081};  // Minério de Ferro-manganês
  std::vector<MapCandidate> list = {
      {10, 10, 3079, info(3079), 0},  // metal, but another type, closer
      {80, 80, 3081, info(3081), 0},
  };
  auto p = features::planNext(c, {0, 0}, list, {});
  REQUIRE(p);
  CHECK(p->mine.tid == 3081);
  CHECK(p->availableCount == 1);
}

TEST_CASE("planner scores by travel time when given, not by the straight line") {
  auto c = cfg();
  std::vector<MapCandidate> list = {
      {10, 10, 3074, info(3074), 0},  // close, but a long way round
      {90, 90, 3079, info(3079), 0},
      {20, 20, 3074, info(3074), 5'000},  // respawning: its travel is never asked for
  };
  int asked = 0;
  c.travelSeconds = [&](features::Point2, features::Point2 to) {
    ++asked;
    return to.x < 50 ? 250.0 : 25.0;
  };
  auto p = features::planNext(c, {0, 0}, list, {});
  REQUIRE(p);
  CHECK(p->mine.tid == 3079);
  CHECK(asked == 2);
}
