#include "features/flight_shape.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

void shapeFlight(const FlightShape& shape, FlightPlan& plan, const platform::Vec3& from) {
  if (!shape.obstacles || (plan.cruiseY > 0 && plan.clearM <= 0)) return;
  if (plan.landAtEnd)
    if (auto open = openLanding(shape.ground, shape.obstacles, {plan.goal.x, plan.goal.z}, shape.besideM)) {
      plan.goal.x = static_cast<float>(open->x);
      plan.goal.z = static_cast<float>(open->z);
      plan.arriveM = std::min(plan.arriveM > 0 ? plan.arriveM : 3.0, 3.0);  // the open place can be small
    }
  auto top = highestGround(withObstacles(shape.ground, shape.obstacles), {from.x, from.z}, {plan.goal.x, plan.goal.z});
  double usual = plan.cruiseY > 0 ? plan.cruiseY : from.y + shape.altitudeM;
  if (top) plan.cruiseY = std::max(usual, *top + std::max(shape.clearanceM, plan.clearM));
}

namespace {

// Dry, even ground a little over the water, the ring nearest to the swimmer first, then toward the goal.
std::optional<Point2> shore(const FlightShape& shape, const platform::Vec3& from, const platform::Vec3& goal) {
  constexpr double kPi = 3.14159265358979;
  constexpr int kWays = 24;
  for (double r : {15.0, 30.0, 45.0, 60.0, 80.0, 105.0, 140.0, 180.0}) {
    std::optional<Point2> best;
    double bestD = 0;
    for (int i = 0; i < kWays; ++i) {
      Point2 p{from.x + r * std::cos(2 * kPi * i / kWays), from.z + r * std::sin(2 * kPi * i / kWays)};
      auto h = shape.ground(static_cast<float>(p.x), static_cast<float>(p.z));
      if (!h || *h < from.y + 1.5F || *h > from.y + 12 || !openGround(shape.ground, shape.obstacles, p)) continue;
      if (double d = std::hypot(p.x - goal.x, p.z - goal.z); !best || d < bestD) best = p, bestD = d;
    }
    if (best) return best;
  }
  return std::nullopt;
}

}  // namespace

std::optional<LaunchSpot> launchSpot(const FlightShape& shape, const platform::Vec3& from, const platform::Vec3& goal,
                                     bool swimming) {
  std::optional<Point2> p;
  if (swimming) {
    p = shore(shape, from, goal);
  } else {
    auto over = shape.obstacles ? shape.obstacles(from.x, from.z) : std::nullopt;
    if (over && *over > from.y + 4) p = openLanding(shape.ground, shape.obstacles, {from.x, from.z}, shape.besideM);
  }
  if (!p) return std::nullopt;
  return LaunchSpot{{static_cast<float>(p->x), from.y, static_cast<float>(p->z)}, swimming ? "water" : "roof"};
}

}  // namespace tcg::features
