#pragma once
// A Navigator flight over a map with known buildings: high enough over all of them, and down in the
// open when the goal stands under a roof. Pure: no Client, no clock.
#include "features/air_height.h"
#include "features/flight.h"

#include <optional>

namespace tcg::features {

struct FlightShape {
  GroundHeight ground;     // terrain or water surface
  GroundHeight obstacles;  // tops of buildings and rocks; nullopt where there is none
  double altitudeM = 64;   // the usual cruise over the takeoff
  double clearanceM = 15;  // over the highest building on the way
  double besideM = 82;     // look this far for open ground (scripts/quest-run, live)
};

// Raises plan.cruiseY over what is on the way and, for a flight that lands, moves plan.goal beside the
// roof. Leaves the plan alone where the ground is unknown, and one whose exact height the caller chose
// (cruiseY without clearM: a hop level with an NPC's floor).
void shapeFlight(const FlightShape& shape, FlightPlan& plan, const platform::Vec3& from);

// Where to take off from when it cannot be here: the shore for a swimmer (the Client refuses the takeoff in
// water), open sky for one under a roof. nullopt: here, or no such place is near.
struct LaunchSpot {
  platform::Vec3 at;
  const char* reason = "";  // water, roof
};
std::optional<LaunchSpot> launchSpot(const FlightShape& shape, const platform::Vec3& from, const platform::Vec3& goal,
                                     bool swimming);

}  // namespace tcg::features
