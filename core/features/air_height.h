#pragma once
// How high a flight has to be, from the map's terrain heights (game/terrain.h). Trees and buildings
// are not in the terrain: the clearance covers them, and a blocked cruise still climbs (flight.h).
// Pure functions: no Client, no clock.
#include "features/route_planner.h"
#include "platform/memory.h"

#include <functional>
#include <optional>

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

}  // namespace tcg::features
