#include "features/air_height.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::descentClear;
using features::highestGround;

namespace {
// Flat at 200 m, with a 260 m hill between x 40 and 60.
std::optional<float> hill(float x, float /*z*/) { return x >= 40 && x <= 60 ? 260.0F : 200.0F; }
}  // namespace

TEST_CASE("air height: the highest ground of the leg, unknown when any of it is") {
  CHECK(highestGround(hill, {0, 0}, {30, 0}) == 200);
  CHECK(highestGround(hill, {0, 0}, {100, 0}) == 260);
  CHECK_FALSE(highestGround({}, {0, 0}, {30, 0}));
  auto edge = [](float x, float) { return x < 50 ? std::optional(200.0F) : std::nullopt; };
  CHECK_FALSE(highestGround(edge, {0, 0}, {100, 0}));
}

TEST_CASE("air height: a way down is clear only over the ground between") {
  platform::Vec3 mine{100, 200, 0};
  CHECK_FALSE(descentClear(hill, {0, 225, 0}, mine, 8, 25));    // through the hill
  CHECK(descentClear(hill, {0, 400, 0}, mine, 8, 25));          // over it
  CHECK(descentClear(hill, {200, 240, 0}, mine, 8, 25));        // flat side
  CHECK_FALSE(descentClear(hill, {200, 210, 0}, mine, 8, 25));  // too low for so far
  CHECK(descentClear(hill, {110, 201, 0}, mine, 8, 25));        // next to it
  CHECK_FALSE(descentClear({}, {200, 400, 0}, mine, 8, 25));
}

TEST_CASE("air height: a climb goes along a ramp when the ground allows it") {
  platform::Vec3 from{100, 200, 0};
  auto east = features::climbRamp(hill, from, {200, 0}, 225, 5, 25);  // plain: 1:2, aimed 10 m past the height
  REQUIRE(east);
  CHECK(east->x == 170);
  CHECK(east->y == 235);
  auto over = features::climbRamp(hill, from, {0, 0}, 285, 5, 25);  // only the 2:1 ramp clears the hill
  REQUIRE(over);
  CHECK(over->x == 52.5F);
  CHECK_FALSE(features::climbRamp(hill, {70, 200, 0}, {0, 0}, 285, 5, 25));  // at its foot: straight up
  CHECK_FALSE(features::climbRamp(hill, from, {110, 0}, 225, 5, 25));        // no room before the goal
  auto steep = features::climbRamp(hill, from, {200, 0}, 260, 5, 25, true);
  REQUIRE(steep);
  CHECK(steep->x == 135);  // 70 m up in 35 m
  CHECK_FALSE(features::climbRamp({}, from, {200, 0}, 225, 5, 25));
}
