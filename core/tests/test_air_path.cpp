#include "features/air_path.h"

#include <catch_amalgamated.hpp>

using tcg::features::AirLayers;
using tcg::features::airPath;
using tcg::features::Point2;
using tcg::features::segmentClear;

namespace {
// A mountain square between x 40..60, z -20..20; a trail round its north side.
AirLayers mountain() {
  AirLayers l;
  l.avoid.push_back({{40, -20}, {60, -20}, {60, 20}, {40, 20}});
  l.trails.push_back({{20, 0, 0}, {30, 40, 0}, {70, 40, 0}, {80, 0, 0}});
  return l;
}
}  // namespace

TEST_CASE("air path: a clear line is flown straight") {
  auto l = mountain();
  auto p = airPath(l, {0, 100}, {100, 100});
  REQUIRE(p.size() == 1);
  CHECK(p[0].x == 100);
}

TEST_CASE("air path: a line through a mountain follows the trail round it") {
  auto l = mountain();
  CHECK_FALSE(segmentClear(l, {0, 0}, {100, 0}));
  auto p = airPath(l, {0, 0}, {100, 0});
  REQUIRE(p.size() >= 2);
  CHECK(p.back().x == 100);
  for (std::size_t i = 0; i + 1 < p.size(); ++i) CHECK(segmentClear(l, {p[i].x, p[i].z}, {p[i + 1].x, p[i + 1].z}));
  bool north = false;
  for (auto& q : p) north = north || q.z >= 40;
  CHECK(north);
}

TEST_CASE("air path: no trail round the mountain flies straight (over it)") {
  AirLayers l;
  l.avoid.push_back({{40, -20}, {60, -20}, {60, 20}, {40, 20}});
  auto p = airPath(l, {0, 0}, {100, 0});
  REQUIRE(p.size() == 1);
}

TEST_CASE("air path: a zone holding the goal does not block it") {
  auto l = mountain();
  CHECK(segmentClear(l, {0, 0}, {50, 0}));
}

TEST_CASE("air path: crossing trails join where they cross") {
  AirLayers l;
  l.avoid.push_back({{40, -20}, {60, -20}, {60, 20}, {40, 20}});
  l.trails.push_back({{0, -50, 0}, {0, 50, 0}});      // west, north-south
  l.trails.push_back({{-10, 45, 0}, {110, 45, 0}});   // north, crosses both
  l.trails.push_back({{100, 50, 0}, {100, -50, 0}});  // east
  auto p = airPath(l, {10, 0}, {90, 0});
  REQUIRE(p.size() >= 2);
  for (std::size_t i = 0; i + 1 < p.size(); ++i) CHECK(segmentClear(l, {p[i].x, p[i].z}, {p[i + 1].x, p[i + 1].z}));
}

TEST_CASE("air path: each trail leg flies at the higher of its two ends") {
  AirLayers l;
  l.avoid.push_back({{40, -20}, {60, -20}, {60, 20}, {40, 20}});
  l.trails.push_back({{20, 0, 0}, {30, 40, 120}, {70, 40, 30}, {80, 0, 0}});
  auto p = airPath(l, {0, 0}, {100, 0});
  REQUIRE(p.size() >= 2);
  CHECK(p.back().alt == 0);  // the leg to the Mine: the Route's own height
  bool high = false;
  for (auto& q : p) high = high || q.alt >= 30;
  CHECK(high);
}

TEST_CASE("air path: length adds up every leg") {
  CHECK(tcg::features::pathLengthM({0, 0}, {{30, 40, 0}, {30, 100, 0}}) == 110);
  CHECK(tcg::features::pathLengthM({0, 0}, {}) == 0);
}
