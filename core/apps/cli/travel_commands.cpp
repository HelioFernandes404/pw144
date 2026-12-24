// tcg itinerary: the price in seconds of every way to a place, from the Client's map files alone.
#include "apps/cli/cli.h"
#include "apps/daemon/trip_planner.h"
#include "features/itinerary.h"
#include "game/obstacles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <sstream>

namespace tcg::cli {

using nlohmann::json;
using platform::Vec3;

namespace {

struct Maps {
  game::Terrain terrain;
  std::optional<game::HullMap> solids;
  std::optional<game::ObstacleMap> tops;
  std::unique_ptr<daemon::TripPlanner> planner;

  explicit Maps(const config::AccountConfig& c)
      : terrain(c.original / "maps" / "world"),
        solids(game::HullMap::open(c.runDir.parent_path() / "shared" / "solids-world.bin")),
        tops(game::ObstacleMap::load(c.runDir.parent_path() / "shared" / "obstacles-world.bin")) {
    auto world = c.original / "maps" / "world";
    auto moves = std::make_shared<game::MoveMap>(world / "movemap");
    moves->loadAll();
    constexpr std::int64_t kSearchMs = 3000;  // a way that takes longer to find is not worth waiting for
    planner = std::make_unique<daemon::TripPlanner>(world, moves, daemon::TripLimits{kSearchMs, kSearchMs, kSearchMs},
                                                    [this](float x, float z, float ground) {
                                                      constexpr float kKerbM = 1.5F;
                                                      auto top = tops ? tops->top(x, z) : std::nullopt;
                                                      return top && *top > ground + kKerbM;
                                                    });
  }

  std::optional<float> ground(float x, float z) {
    auto h = terrain.height(x, z);
    return h ? std::optional(std::max(*h, daemon::kWaterLevel)) : std::nullopt;
  }

  // Metres by dry ground.
  std::optional<double> path(const Vec3& a, const Vec3& b) {
    auto legs = planner->plan({a.x, a.z, b.x, b.z, {}});
    if (!legs || legs->empty()) return std::nullopt;
    double m = 0, x = a.x, z = a.z;
    for (const auto& l : *legs) {
      if (l.swim) return std::nullopt;
      m += std::hypot(l.x - x, l.z - z);
      x = l.x, z = l.z;
    }
    return m;
  }

  features::TravelWorld world() {
    return {[this](float x, float z) { return ground(x, z); },
            [this](const Vec3& a, const Vec3& b) { return !solids || !solids->hit({a.x, a.y, a.z}, {b.x, b.y, b.z}); },
            [this](const Vec3& a, const Vec3& b) { return path(a, b); }};
  }
};

// X,Y,Z or X,Z (then on the ground).
std::optional<Vec3> point(const std::string& s, Maps& maps) {
  auto v = numbers(s);
  if (v.size() == 3) return Vec3{v[0], v[1], v[2]};
  if (v.size() != 2) return std::nullopt;
  auto y = maps.ground(v[0], v[1]);
  if (!y) return std::nullopt;
  return Vec3{v[0], *y, v[1]};
}

}  // namespace

std::vector<float> numbers(const std::string& s) {
  std::vector<float> out;
  for (const char* at = s.c_str();; ++at) {
    char* end = nullptr;
    float v = std::strtof(at, &end);
    if (end == at || (*end && *end != ',') || !std::isfinite(v)) return {};
    out.push_back(v);
    if (!*end) return out;
    at = end;
  }
}

// tcg itinerary FROM GOAL... [--stones X,Z;X,Z...] [--without horse,wings]: world coordinates.
int itineraryCommand(const Args& a) {
  auto c = account(a);
  Maps maps(c);
  std::vector<Vec3> points, waypoints;
  for (std::size_t i = 1; i < a.positional.size(); ++i) {  // 0 is the command
    auto p = point(a.positional[i], maps);
    if (!p) return print({{"error", "expected X,Y,Z or X,Z on the map: " + a.positional[i]}});
    points.push_back(*p);
  }
  if (points.size() < 2) return print({{"error", "expected FROM GOAL..."}});
  std::istringstream stones(a.flag("stones"));
  for (std::string s; std::getline(stones, s, ';');) {
    auto p = point(s, maps);
    if (!p) return print({{"error", "expected X,Y,Z or X,Z on the map: " + s}});
    waypoints.push_back(*p);
  }
  auto without = a.flag("without");
  features::TravelMeans means{without.find("horse") == std::string::npos, without.find("wings") == std::string::npos};
  auto goals = json::array();
  for (std::size_t i = 1; i < points.size(); ++i) {
    auto ways = json::array();
    for (const auto& w : features::itinerary(maps.world(), {}, means, points[0], points[i], waypoints))
      ways.push_back({{"by", w.by},
                      {"stone", w.stone},
                      {"seconds", std::round(w.seconds)},
                      {"cruise_y", std::round(w.cruiseY)},
                      {"path_m", std::round(w.pathM)}});
    goals.push_back(ways);
  }
  return print({{"goals", goals}, {"solids", maps.solids.has_value()}});
}

}  // namespace tcg::cli
