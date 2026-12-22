#include "features/route_planner.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace tcg::features {

bool insidePolygon(const std::vector<Point2>& poly, Point2 p) {
  bool in = false;
  for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
    const auto& a = poly[i];
    const auto& b = poly[j];
    if ((a.z > p.z) != (b.z > p.z) && p.x < (b.x - a.x) * (p.z - a.z) / (b.z - a.z) + a.x) in = !in;
  }
  return in;
}

double weightOf(const PlannerConfig& c, game::MineCategory category) {
  auto it = c.weights.find(category);
  return it == c.weights.end() ? 1.0 : it->second;
}

std::optional<Plan> planNext(const PlannerConfig& c, Point2 from, const std::vector<MapCandidate>& list,
                             const std::set<MapKey>& excluded) {
  std::optional<Plan> bestAvailable, firstRespawn;
  double bestScore = -1;
  int availableCount = 0;
  for (const auto& m : list) {
    if (!m.info || !c.categories.count(m.info->category)) continue;
    if (!c.mineTids.empty() && !c.mineTids.count(m.info->tid)) continue;
    double w = weightOf(c, m.info->category);
    if (w <= 0) continue;
    if (excluded.count(keyOf(m))) continue;
    if (c.area.size() >= 3 && !insidePolygon(c.area, {double(m.x), double(m.z)})) continue;
    if (std::any_of(c.dangers.begin(), c.dangers.end(),
                    [&](const DangerZone& z) { return std::hypot(m.x - z.x, m.z - z.z) <= z.r; }))
      continue;
    double d = std::hypot(m.x - from.x, m.z - from.z);
    if (m.remainingMs <= 0) {
      ++availableCount;
      double travelS = c.travelSeconds ? c.travelSeconds(from, {double(m.x), double(m.z)}) : d / c.walkSpeedMps;
      double score = w / (travelS + c.gatherSeconds);
      if (score > bestScore) {
        bestScore = score;
        bestAvailable = Plan{m, d, true, 0};
      }
    } else {
      // The one that respawns first; when equal, the nearest.
      if (!firstRespawn || m.remainingMs < firstRespawn->mine.remainingMs ||
          (m.remainingMs == firstRespawn->mine.remainingMs && d < firstRespawn->distanceM))
        firstRespawn = Plan{m, d, false, 0};
    }
  }
  auto plan = bestAvailable ? bestAvailable : firstRespawn;
  if (plan) plan->availableCount = availableCount;
  return plan;
}

}  // namespace tcg::features
