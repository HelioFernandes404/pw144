#pragma once
// Chooses the next Mine of a Route Area from the server's map list (docs/design/phase-0.3.md):
// always an available Mine, by best weight per second (travel + gathering); with none available,
// the Mine that respawns first. Pure functions: no Client, no clock.
#include "game/catalog.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace tcg::features {

struct Point2 {
  double x = 0, z = 0;
};

// Even-odd rule; points on an edge may fall either way.
bool insidePolygon(const std::vector<Point2>& polygon, Point2 p);

struct MapCandidate {
  int x = 0, z = 0;
  std::uint32_t tid = 0;
  const game::MineInfo* info = nullptr;
  std::int64_t remainingMs = 0;  // <= 0: available now
};

// Stable identity of a map entry (positions are whole metres).
struct MapKey {
  int x = 0, z = 0;
  std::uint32_t tid = 0;
  auto operator<=>(const MapKey&) const = default;
};
inline MapKey keyOf(const MapCandidate& c) { return {c.x, c.z, c.tid}; }

// A circle whose Mines are left alone: monsters there kill the character.
struct DangerZone {
  double x = 0, z = 0, r = 0;
};

struct PlannerConfig {
  std::vector<DangerZone> dangers;
  std::vector<Point2> area;
  std::set<game::MineCategory> categories;
  std::map<game::MineCategory, double> weights;  // missing = 1
  std::set<std::uint32_t> mineTids;              // non-empty: only these Mine types
  double walkSpeedMps = 4.5;
  double gatherSeconds = 8;
  // Seconds to get from one point to another; empty = a straight walk at walkSpeedMps. Asked only
  // for available Mines.
  std::function<double(Point2 from, Point2 to)> travelSeconds;
};

struct Plan {
  MapCandidate mine;
  double distanceM = 0;
  bool available = false;
  int availableCount = 0;
};

double weightOf(const PlannerConfig& c, game::MineCategory category);

// `excluded`: entries known to be gone or failing. nullopt when nothing in the Area qualifies.
std::optional<Plan> planNext(const PlannerConfig& c, Point2 from, const std::vector<MapCandidate>& list,
                             const std::set<MapKey>& excluded);

}  // namespace tcg::features
