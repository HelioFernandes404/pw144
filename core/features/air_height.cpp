#include "features/air_height.h"

#include <algorithm>
#include <cmath>
#include <utility>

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

GroundHeight withObstacles(GroundHeight terrain, GroundHeight obstacles) {
  return [ground = std::move(terrain), solid = std::move(obstacles)](float x, float z) -> std::optional<float> {
    auto h = ground(x, z);
    if (!h) return std::nullopt;
    auto top = solid(x, z);
    return top ? std::max(*h, *top) : *h;
  };
}

std::optional<double> airSeconds(const GroundHeight& ground, const AirCost& cost, Point2 from, double fromY,
                                 const std::vector<Point2>& points, double toY) {
  double seconds = 0, y = fromY;
  for (const auto& p : points) {
    auto top = highestGround(ground, from, p);
    if (!top) return std::nullopt;
    double cruise = *top + cost.clearanceM;
    seconds += cost.legS + (std::fabs(cruise - y) + std::hypot(p.x - from.x, p.z - from.z)) / cost.speedMps;
    y = cruise;
    from = p;
  }
  return seconds + std::fabs(y - toY) / cost.speedMps;
}

std::optional<Point2> wayAround(const GroundHeight& ground, const AirCost& cost, Point2 from, double fromY, Point2 to, double toY,
                                const std::function<bool(Point2 via)>& allowed, double minGainS) {
  double dx = to.x - from.x, dz = to.z - from.z, len = std::hypot(dx, dz);
  auto straight = airSeconds(ground, cost, from, fromY, {to}, toY);
  if (!straight || len < 2 * kStepM) return std::nullopt;
  // No way round is quicker than a level flight at this distance: most ways end here, without looking.
  double least = 2 * cost.legS + (len + std::fabs(toY - fromY)) / cost.speedMps;
  if (*straight - minGainS <= least) return std::nullopt;
  // The highest place on the way.
  double peakT = 0, peak = -1e9;
  int steps = static_cast<int>(std::ceil(len / kStepM));
  for (int i = 0; i <= steps; ++i) {
    double t = static_cast<double>(i) / steps;
    Point2 p{from.x + dx * t, from.z + dz * t};
    if (auto h = highestGround(ground, p, p); h && *h > peak) peak = *h, peakT = t;
  }
  std::optional<Point2> best;
  double bestS = *straight - minGainS;
  for (double side : {30.0, -30.0, 60.0, -60.0, 120.0, -120.0}) {
    Point2 via{from.x + dx * peakT - dz / len * side, from.z + dz * peakT + dx / len * side};
    if (allowed && !allowed(via)) continue;
    if (auto s = airSeconds(ground, cost, from, fromY, {via, to}, toY); s && *s < bestS) bestS = *s, best = via;
  }
  return best;
}

bool openGround(const GroundHeight& terrain, const GroundHeight& obstacles, Point2 p) {
  constexpr double kRoomM = 4, kEvenM = 3;  // the landing comes down a few metres off
  double lo = 1e9, hi = -1e9;
  for (double x : {-kRoomM, 0.0, kRoomM})
    for (double z : {-kRoomM, 0.0, kRoomM}) {
      auto px = static_cast<float>(p.x + x), pz = static_cast<float>(p.z + z);
      auto h = terrain(px, pz);
      if (!h) return false;
      if (auto top = obstacles ? obstacles(px, pz) : std::nullopt; top && *top > *h + 1) return false;
      lo = std::min(lo, static_cast<double>(*h));
      hi = std::max(hi, static_cast<double>(*h));
    }
  return hi - lo <= kEvenM;
}

std::optional<Point2> openLanding(const GroundHeight& terrain, const GroundHeight& obstacles, Point2 goal, double maxM) {
  constexpr double kRoofM = 3, kPi = 3.14159265358979;
  auto gx = static_cast<float>(goal.x), gz = static_cast<float>(goal.z);
  auto floor = terrain(gx, gz), roof = obstacles(gx, gz);
  if (!floor || !roof || *roof <= *floor + kRoofM) return std::nullopt;
  for (int ring = 1; ring * kStepM <= maxM; ++ring) {
    double r = ring * kStepM;
    int points = std::max(8, static_cast<int>(2 * kPi * r / kStepM));
    for (int i = 0; i < points; ++i) {
      Point2 p{goal.x + r * std::cos(2 * kPi * i / points), goal.z + r * std::sin(2 * kPi * i / points)};
      if (openGround(terrain, obstacles, p)) return p;
    }
  }
  return std::nullopt;
}

}  // namespace tcg::features
