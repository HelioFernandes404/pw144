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

double secondsFor(const PlannerConfig& c, Point2 from, const MapCandidate& m) {
  Point2 to{double(m.x), double(m.z)};
  double travelS = c.travelSeconds ? c.travelSeconds(from, to) : std::hypot(to.x - from.x, to.z - from.z) / c.walkSpeedMps;
  return travelS + c.gatherSeconds;
}

static bool ofRoute(const PlannerConfig& c, const MapCandidate& m) {
  return m.info && c.categories.count(m.info->category) && (c.mineTids.empty() || c.mineTids.count(m.info->tid)) &&
         weightOf(c, m.info->category) > 0 && (c.area.size() < 3 || insidePolygon(c.area, {double(m.x), double(m.z)}));
}

static bool inDanger(const PlannerConfig& c, const MapCandidate& m) {
  return std::any_of(c.dangers.begin(), c.dangers.end(),
                     [&](const DangerZone& z) { return std::hypot(m.x - z.x, m.z - z.z) <= z.r; });
}

const char* mineStateName(MineState s) {
  switch (s) {
    case MineState::Available: return "available";
    case MineState::Respawning: return "respawning";
    case MineState::Held: return "held";
    case MineState::Danger: return "danger";
  }
  return "?";
}

Survey surveyMines(const PlannerConfig& c, Point2 from, const std::vector<MapCandidate>& list, const std::set<MapKey>& excluded,
                   std::size_t keep) {
  Survey out;
  for (const auto& m : list) {
    if (!ofRoute(c, m)) continue;
    auto state = inDanger(c, m)             ? MineState::Danger
                 : excluded.count(keyOf(m)) ? MineState::Held
                 : m.remainingMs > 0        ? MineState::Respawning
                                            : MineState::Available;
    ++out.counts[state];
    out.nearest.push_back({m, state, std::hypot(m.x - from.x, m.z - from.z), 0});
  }
  std::sort(out.nearest.begin(), out.nearest.end(), [](const auto& a, const auto& b) { return a.distanceM < b.distanceM; });
  if (out.nearest.size() > keep) out.nearest.resize(keep);
  for (auto& n : out.nearest)
    if (n.state == MineState::Available) n.seconds = secondsFor(c, from, n.mine);
  return out;
}

std::optional<Plan> planNext(const PlannerConfig& c, Point2 from, const std::vector<MapCandidate>& list,
                             const std::set<MapKey>& excluded) {
  std::optional<Plan> bestAvailable, firstRespawn;
  double bestScore = -1, bestPlainScore = -1;
  std::optional<Plan::Passed> bestPlain;  // without placeSeconds
  int availableCount = 0;
  for (const auto& m : list) {
    if (excluded.count(keyOf(m)) || !ofRoute(c, m) || inDanger(c, m)) continue;
    double w = weightOf(c, m.info->category);
    double d = std::hypot(m.x - from.x, m.z - from.z);
    if (m.remainingMs <= 0) {
      ++availableCount;
      double seconds = secondsFor(c, from, m);
      double plainScore = w / seconds;
      double score = c.placeSeconds ? w / (seconds + c.placeSeconds(m)) : plainScore;
      if (score > bestScore) {
        bestScore = score;
        bestAvailable = Plan{m, d, true, 0, seconds, std::nullopt};
      }
      if (plainScore > bestPlainScore) {
        bestPlainScore = plainScore;
        bestPlain = Plan::Passed{m, seconds};
      }
    } else {
      // The one that respawns first; when equal, the nearest.
      if (!firstRespawn || m.remainingMs < firstRespawn->mine.remainingMs ||
          (m.remainingMs == firstRespawn->mine.remainingMs && d < firstRespawn->distanceM))
        firstRespawn = Plan{m, d, false, 0, 0, std::nullopt};
    }
  }
  if (bestAvailable && bestPlain && keyOf(bestPlain->mine) != keyOf(bestAvailable->mine)) bestAvailable->passed = bestPlain;
  auto plan = bestAvailable ? bestAvailable : firstRespawn;
  if (plan) plan->availableCount = availableCount;
  return plan;
}

}  // namespace tcg::features
