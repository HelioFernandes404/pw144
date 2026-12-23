#pragma once
// How high a flight has to be, from the map's terrain heights (game/terrain.h), with buildings and
// rocks on top when [world] obstacles is on (game/obstacles.h). Trees are in neither: the clearance
// covers them, and a blocked cruise still climbs (flight.h).
// Pure functions: no Client, no clock.
#include "features/route_planner.h"
#include "platform/memory.h"

#include <functional>
#include <optional>
#include <vector>

namespace tcg::features {

// Ground (or water surface) height at (x, z); nullopt = unknown there.
using GroundHeight = std::function<std::optional<float>(float x, float z)>;

// The highest ground in a corridor along a-b; nullopt when any of it is unknown.
std::optional<double> highestGround(const GroundHeight& ground, Point2 a, Point2 b);

// Can the character go down in a straight line from `from` to a Mine at `to`? The line has to stay
// marginM over the ground, except in the last nearM.
bool descentClear(const GroundHeight& ground, const platform::Vec3& from, const platform::Vec3& to, double marginM, double nearM);

// Where to aim a climb from `from` to cruiseY on the way to `to`: the gentlest ramp of 1:2, 1:1 or 2:1 that
// stays marginM over the ground after the first nearM, aimed past cruiseY. nullopt: go straight up.
// steep: only 2:1 (just hit: nearly as fast up as straight, and away from there).
std::optional<platform::Vec3> climbRamp(const GroundHeight& ground, const platform::Vec3& from, Point2 to, double cruiseY,
                                        double marginM, double nearM, bool steep = false);

// The higher of the two at each point; unknown where the terrain is.
GroundHeight withObstacles(GroundHeight terrain, GroundHeight obstacles);

struct AirCost {
  double clearanceM = 25;  // over the highest ground of each leg
  double speedMps = 7.5;   // along, up and down
  double legS = 2;         // each further leg
};
// Seconds from `from` at height fromY through `points`, each leg at its own cruise height, and down
// to toY at the end; nullopt where the ground is unknown.
std::optional<double> airSeconds(const GroundHeight& ground, const AirCost& cost, Point2 from, double fromY,
                                 const std::vector<Point2>& points, double toY);
// A point beside the highest place of the straight way: round it is at least minGainS faster than
// over it. nullopt: fly straight. `allowed`: places the caller accepts (empty = all).
std::optional<Point2> wayAround(const GroundHeight& ground, const AirCost& cost, Point2 from, double fromY, Point2 to, double toY,
                                const std::function<bool(Point2 via)>& allowed = {}, double minGainS = 5);

// A place to land on or take off from: open sky and even ground over a disc of a few metres.
bool openGround(const GroundHeight& terrain, const GroundHeight& obstacles, Point2 p);
// Where to land for a goal under a roof: the nearest place to it, within maxM, with open sky and
// even ground. nullopt: the goal itself is in the open (or nothing near it is).
std::optional<Point2> openLanding(const GroundHeight& terrain, const GroundHeight& obstacles, Point2 goal, double maxM = 60);

}  // namespace tcg::features
