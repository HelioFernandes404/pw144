#pragma once
// A flight's course over a Route Area: straight, unless the line crosses an avoid zone (a mountain
// drawn on the Route UI, scripts/route-ui); then along the drawn trails, the shortest way.
// Pure functions: no Client, no clock.
#include "features/route_planner.h"

#include <vector>

namespace tcg::features {

// A trail point; alt is the flight height over the ground there, 0 = the Route's fly_altitude_m.
struct AirPoint {
  double x = 0, z = 0, alt = 0;
};

struct AirLayers {
  std::vector<std::vector<AirPoint>> trails;  // polylines, at least 2 points each
  std::vector<std::vector<Point2>> avoid;     // polygons, at least 3 points each
};

// False when a-b crosses an avoid zone. A zone holding a or b is ignored (no way around it).
bool segmentClear(const AirLayers& l, Point2 a, Point2 b);

// The points to fly through, the last one `to` (alt 0). Just {to} when the line is clear, or when
// no trail leads around the zone (the flight then goes over it). Each point's alt is the height to
// fly the leg to it: the higher of its two ends on a trail.
std::vector<AirPoint> airPath(const AirLayers& l, Point2 from, Point2 to);

// Metres flown from `from` through every point of the path.
double pathLengthM(Point2 from, const std::vector<AirPoint>& path);

}  // namespace tcg::features
