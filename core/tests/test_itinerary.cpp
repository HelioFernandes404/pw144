#include "features/itinerary.h"

#include <catch_amalgamated.hpp>

#include <cmath>

using namespace tcg;
using features::itinerary;
using platform::Vec3;

namespace {
// Flat ground at 200, nothing on it, ground paths `factor` times the straight line.
features::TravelWorld plain(double factor = 1.1) {
  return {[](float, float) { return std::optional(200.0F); }, [](const Vec3&, const Vec3&) { return true; },
          [factor](const Vec3& a, const Vec3& b) { return std::optional(factor * std::hypot(a.x - b.x, a.z - b.z)); }};
}
const features::TravelCost kCost;
const Vec3 kHome{0, 200, 0};
}  // namespace

TEST_CASE("itinerary: feet near, horse in the open, wings when the way round is long") {
  CHECK(itinerary(plain(), kCost, {}, kHome, {50, 200, 0}, {}).front().by == "feet");
  CHECK(itinerary(plain(), kCost, {}, kHome, {600, 200, 0}, {}).front().by == "horse");
  auto round = itinerary(plain(2.5), kCost, {}, kHome, {600, 200, 0}, {});
  CHECK(round.front().by == "wings");
  CHECK(round.size() == 2);  // the horse is still there for when the wings fail
  CHECK(itinerary(plain(2.5), kCost, {true, false}, kHome, {600, 200, 0}, {}).front().by == "horse");
}

TEST_CASE("itinerary: a deck in the sky is only for wings") {
  auto ways = itinerary(plain(), kCost, {}, kHome, {600, 260, 0}, {});
  REQUIRE(ways.size() == 1);
  CHECK(ways.front().by == "wings");
  CHECK(ways.front().cruiseY > 260);
  CHECK(itinerary(plain(), kCost, {true, false}, kHome, {600, 260, 0}, {}).empty());
}

TEST_CASE("itinerary: a stone when it saves 30 s, to the waypoint that leaves the least") {
  std::vector<Vec3> points{{5000, 200, 0}, {1900, 200, 0}, {2400, 200, 0}};
  auto far = itinerary(plain(), kCost, {}, kHome, {2000, 200, 0}, points);
  CHECK(far.front().stone == 1);
  CHECK(far.front().by == "horse");
  CHECK(far.back().stone == -1);
  auto near = itinerary(plain(), kCost, {}, kHome, {300, 200, 0}, {{290, 200, 0}});  // 65 s against 14: worth it
  CHECK(near.front().stone == 0);
  auto close = itinerary(plain(), kCost, {}, kHome, {100, 200, 0}, {{95, 200, 0}});  // 38 s against 13
  CHECK(close.front().stone == -1);
}

TEST_CASE("itinerary: flies under an island in the sky, over a wall, and by a deck at its end") {
  auto w = plain();
  // The lines are level: solid between `lo` and `hi` over x 200..300.
  float lo = 350, hi = 600;
  w.clear = [&](const Vec3& a, const Vec3& b) {
    return a.y < lo || a.y > hi || std::max(a.x, b.x) < 200 || std::min(a.x, b.x) > 300;
  };
  auto under = features::lowestCruise(w, kHome, {500, 200, 0});
  REQUIRE(under);
  CHECK(*under == Catch::Approx(215));
  lo = 200;
  CHECK(features::lowestCruise(w, kHome, {500, 200, 0}).value_or(0) > 600);
  hi = 5000;
  CHECK_FALSE(features::lowestCruise(w, kHome, {500, 200, 0}));
  w.ground = [](float, float) { return std::optional<float>(); };
  CHECK_FALSE(features::lowestCruise(w, kHome, {500, 200, 0}));
}
