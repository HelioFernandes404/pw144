#pragma once
// Auto Farm walking a loop over the spawns of the monsters it wants (Auto Quest, active_only): which
// stop comes next, when the current one counts as visited, and where the monsters really were (the
// spawn data is approximate). Pure state over positions and the clock.
#include "platform/memory.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace tcg::features {

struct PatrolConfig {
  double reachM = 18;           // this close to a stop: visited
  std::int64_t waitMs = 1000;   // at the stop: the Client loads what is around, then on; no wait for a respawn
  std::int64_t stillMs = 4000;  // no movement this long within nearM of the stop: no way closer
  double nearM = 60;
  double sameM = 30;  // a monster seen this close to a stop: the stop is really there
};

class Patrol {
 public:
  struct Stop {
    double x = 0, z = 0;
    bool operator==(const Stop&) const = default;
  };

  explicit Patrol(PatrolConfig config = {}) : c_(config) {}

  // A hunt of `tids` over `stops`; places where they were seen this session come instead of the stops
  // next to them. No stops: off.
  void set(const std::vector<Stop>& stops, const std::set<std::uint32_t>& tids);
  bool on() const { return !stops_.empty(); }
  const std::vector<Stop>& stops() const { return stops_; }

  // A wanted monster, before the fight moved it. Kept for the session.
  void saw(std::uint32_t tid, const Stop& at);
  // On the way to `at`: marks what is passed; true: arrived, or standing still near it (no way closer).
  bool reached(const platform::Vec3& here, const Stop& at, std::int64_t nowMs);
  // Nothing to fight at the stop: true once that lasted waitMs. fighting() starts it over.
  bool empty(std::int64_t nowMs);
  void fighting() { emptyMs_ = stillMs_ = -1; }
  // Leaves the current stop: the nearest one to `here` not visited this lap, or, when the lap is
  // over, the nearest of the others; nullopt: there is no other.
  std::optional<Stop> next(const platform::Vec3& here);

 private:
  struct Seen {
    std::uint32_t tid = 0;
    Stop at;
  };
  void merge(const Stop& at);
  void markNear(const platform::Vec3& here);
  std::size_t nearest(const Stop& at) const;

  PatrolConfig c_;
  std::vector<Stop> stops_;
  std::vector<bool> visited_;
  std::optional<std::size_t> current_;
  std::vector<Seen> seen_;
  std::int64_t emptyMs_ = -1, stillMs_ = -1;
  platform::Vec3 still_{};
};

}  // namespace tcg::features
