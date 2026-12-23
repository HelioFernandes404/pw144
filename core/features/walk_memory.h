#pragma once
// What walking teaches (re/notes/walking.md): places that stopped the character, as circles that grow
// with every hit, and trails that got through. Pure: no Client, no clock, no files.
#include "game/movemap.h"
#include "platform/memory.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace tcg::features {

inline constexpr float kHazardMaxR = 22;

// Adds a hit to the known hazards: one that touches a known circle makes it bigger (the smallest circle
// over both, up to kHazardMaxR), one inside a known circle widens it. Returns the circle it ended in, with
// seenS 0 (new or changed), or nullptr when nothing changed.
const game::Hazard* learnHazard(std::vector<game::Hazard>& known, game::Hazard hit);
// The character walks at p: a circle that covers p was too big. It shrinks to leave p outside; nothing
// left of it: r 0, which saveHazards() takes out of the file. True when one changed.
bool passThroughHazards(std::vector<game::Hazard>& known, const platform::Vec3& p, const platform::Vec3& start);
// The circles a plan to `goal` keeps out of: never over the goal itself.
std::vector<game::Hazard> hazardsToAvoid(const std::vector<game::Hazard>& known, const platform::Vec3& goal);

// A circle known to stop the character lies on the straight way, or beside it.
bool troubleBetween(const std::vector<game::Hazard>& known, const platform::Vec3& from, const platform::Vec3& to);

using TrailPoint = std::pair<float, float>;  // x, z
using Trail = std::vector<TrailPoint>;

// Ways walked to the end without a stuck, about kStepM between points.
class TrailBook {
 public:
  static constexpr double kStepM = 8, kMinM = 30, kNearM = 25;
  static constexpr std::size_t kMost = 300;  // the oldest go first
  // False: too short to be worth keeping. One with the same two ends replaces the old one.
  bool add(Trail t);
  // The part of a trail (either way along it) that passes near `from` and then near `to`; empty: none.
  Trail follow(const platform::Vec3& from, const platform::Vec3& to) const;
  const std::vector<Trail>& all() const { return trails_; }

 private:
  std::vector<Trail> trails_;
};

}  // namespace tcg::features
