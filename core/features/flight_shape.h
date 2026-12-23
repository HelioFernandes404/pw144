#pragma once
// A Navigator flight over a map with known buildings: high enough over all of them, and down in the
// open when the goal stands under a roof. Pure: no Client, no clock.
#include "features/air_height.h"
#include "features/flight.h"

namespace tcg::features {

struct FlightShape {
  GroundHeight ground;     // terrain or water surface
  GroundHeight obstacles;  // tops of buildings and rocks; nullopt where there is none
  double altitudeM = 64;   // the usual cruise over the takeoff
  double clearanceM = 15;  // over the highest building on the way
};

// Sets plan.cruiseY and, for a flight that lands, moves plan.goal beside the roof. Leaves the plan
// alone where the ground is unknown.
void shapeFlight(const FlightShape& shape, FlightPlan& plan, const platform::Vec3& from);

}  // namespace tcg::features
