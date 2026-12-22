#include "features/air_height.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {
namespace {
constexpr double kStepM = 4;  // the terrain grid is 2 m
constexpr double kSideM = 4;  // half the corridor
}  // namespace

std::optional<double> highestGround(const GroundHeight& ground, Point2 a, Point2 b) {
  if (!ground) return std::nullopt;
  double dx = b.x - a.x, dz = b.z - a.z, len = std::hypot(dx, dz);
  double sideX = len > 0 ? -dz / len * kSideM : 0, sideZ = len > 0 ? dx / len * kSideM : 0;
  int steps = std::max(1, static_cast<int>(std::ceil(len / kStepM)));
  std::optional<double> best;
  for (int i = 0; i <= steps; ++i) {
    double t = static_cast<double>(i) / steps;
    for (int side = -1; side <= 1; ++side) {
      auto h = ground(static_cast<float>(a.x + dx * t + sideX * side), static_cast<float>(a.z + dz * t + sideZ * side));
      if (!h) return std::nullopt;
      best = std::max(best.value_or(*h), static_cast<double>(*h));
    }
  }
  return best;
}

bool descentClear(const GroundHeight& ground, const platform::Vec3& from, const platform::Vec3& to, double marginM,
                  double nearM) {
  if (!ground) return false;
  Point2 a{from.x, from.z}, b{to.x, to.z};
  double len = std::hypot(b.x - a.x, b.z - a.z);
  if (len <= nearM) return true;
  int steps = std::max(1, static_cast<int>(std::ceil((len - nearM) / kStepM)));
  for (int i = 0; i <= steps; ++i) {
    double t = (len - nearM) / len * i / steps;
    Point2 p{a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t};
    double y = from.y + (static_cast<double>(to.y) - from.y) * t;
    auto h = highestGround(ground, p, p);
    if (!h || y < *h + marginM) return false;
  }
  return true;
}

std::optional<platform::Vec3> climbRamp(const GroundHeight& ground, const platform::Vec3& from, Point2 to, double cruiseY,
                                        double marginM, double nearM, bool steep) {
  constexpr double kPastM = 10;  // the Client brakes near the end of the line
  double up = cruiseY - from.y, dx = to.x - from.x, dz = to.z - from.z, len = std::hypot(dx, dz);
  if (!ground || up < 3) return std::nullopt;
  for (double run : {2.0, 1.0, 0.5}) {
    if (steep && run > 0.5) continue;
    double along = (up + kPastM) * run;
    if (along > len) continue;
    platform::Vec3 aim{static_cast<float>(from.x + dx / len * along), static_cast<float>(cruiseY + kPastM),
                       static_cast<float>(from.z + dz / len * along)};
    // The same line as a way down, seen from its top.
    if (descentClear(ground, aim, from, marginM, nearM)) return aim;
  }
  return std::nullopt;
}

}  // namespace tcg::features
