#pragma once
// One price in seconds for every way to a place: feet, horse, wings, and a teleport stone before one of
// them (docs/design/itinerary.md). Pure functions over the map: no Client, no clock.
#include "features/air_height.h"
#include "platform/memory.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

// Measured on account 4, 2026-12-23: 36 flights (median error 5 s without the overhead's bad tail) and 62
// rides. The fixed seconds are means, so what a way loses by getting stuck is in them.
struct TravelCost {
  double feetMps = 4.8;
  double horseMps = 8, horseS = 24;  // on 3.3 s, off 1.5 s, the rest lost on the way
  double wingsMps = 5.5, wingsS = 20, upSPerM = 0.18, downSPerM = 0.1;
  double stoneS = 12;       // 6 s and as much to land, stop and load
  double stoneSavesS = 30;  // a stone is spent only for this much
  double feetMaxM = 80;     // farther: horse or wings
};

struct TravelWorld {
  GroundHeight ground;  // terrain, or the water over it
  // True when no solid cuts the straight line.
  std::function<bool(const platform::Vec3& a, const platform::Vec3& b)> clear;
  // Metres by ground; nullopt: no dry way known.
  std::function<std::optional<double>(const platform::Vec3& a, const platform::Vec3& b)> path;
};

// The lowest height at which the flight a-b meets neither terrain nor solid, going straight up at a and
// straight down at b: under an island in the sky when there is room, not over it. A roof over an end does
// not count (one walks out from under it). nullopt: unknown ground, or nothing free below maxY.
std::optional<double> lowestCruise(const TravelWorld& w, const platform::Vec3& a, const platform::Vec3& b, double maxY = 760);

struct TravelWay {
  std::string by;  // feet, horse, wings
  int stone = -1;  // index of the waypoint a stone goes to first; -1: none
  double seconds = 0;
  double cruiseY = 0;  // wings
  double pathM = 0;    // feet and horse
};
struct TravelMeans {
  bool horse = true, wings = true;
};
// From the cheapest to the dearest; one entry for each way that exists. A stone that saves too little is
// placed after the ways without one.
std::vector<TravelWay> itinerary(const TravelWorld& w, const TravelCost& c, const TravelMeans& means, const platform::Vec3& from,
                                 const platform::Vec3& goal, const std::vector<platform::Vec3>& waypoints);

}  // namespace tcg::features
