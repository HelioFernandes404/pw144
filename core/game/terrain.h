#pragma once
// Terrain heights of a map from its world_N.t2bk files ("TBKB" v6; re/notes/movement.md):
// 1024 m sub-terrains, N = row * cols + col + 1 counted from the north-west corner; each holds
// 16 x 16 blocks of 64 m, 36-byte header + zlib streams, stream 0 = 33 x 33 f32 vertex heights
// on a 2 m grid, row 0 north. Loaded lazily, block by block.
#include "game/movemap.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tcg::game {

struct TerrainLayout {
  float west = -4096, north = 5632;  // world: x0 and z of the north edge
  int cols = 8, rows = 11;           // sub-terrains of 1024 m
};

// The 33 x 33 heights of block b of one .t2bk image; nullopt when malformed.
std::optional<std::vector<float>> parseTerrainBlock(std::span<const std::byte> file, int block);

// Walking/swimming plan over terrain heights alone (no movemap there, or crossing water): a 2 m
// grid A*. Land cells step at most maxStepM per cell; cells under waterLevel - 0.3 are swum
// (swimCost per metre); water is left only onto land at most exitAboveM over the surface, so a
// swim always aims at a beach, never a cliff. Buildings and rocks are invisible here: the
// Navigator learns them as hazards.
struct TerrainRouteOptions {
  float waterLevel = 216;
  float maxStepM = 1.4F;  // per 2 m: ~35 degrees
  float maxDropIntoWaterM = 6;
  float exitAboveM = 2;
  float swimCost = 3;
  float slideSlope = 1.5F;  // rise over run where the character starts to slide
  float steepCost = 15;
  float marginM = 150;  // search box around both ends
  float waypointM = 20;
  // Where a movemap knows the ground, its walkable bit wins on land: walls and buildings block, and
  // a road or ramp between two walkable cells is never too steep for the height grid; water is
  // still swum. Returns nullopt where it has no data.
  std::function<std::optional<bool>(float x, float z)> walkable;
  // Something stands on the ground at (x, z) (a building, a rock, a carcass; obstacles.h). Not a wall: gates,
  // stairs and floors look the same there. Gone round when the detour is a fair one.
  std::function<bool(float x, float z)> solid;
  float solidCost = 6, besideSolidCost = 2;
  std::function<bool()> stop;  // asked now and then: true gives the search up (no route)
};
struct TerrainLeg {
  float x = 0, z = 0;
  bool swim = false;  // this leg ends in water
};

class Terrain {
 public:
  explicit Terrain(std::filesystem::path dir, std::string prefix = "world", TerrainLayout layout = {});
  // Bilinear height at (x, z); nullopt outside the map or when the file is missing.
  std::optional<float> height(float x, float z);
  // Route from a to b; empty when there is none inside the search box.
  std::vector<TerrainLeg> route(float ax, float az, float bx, float bz, const TerrainRouteOptions& o = {},
                                const std::vector<Hazard>& avoid = {});

 private:
  const std::vector<float>* block(int sub, int b);
  std::filesystem::path dir_;
  std::string prefix_;
  TerrainLayout l_;
  std::map<int, std::vector<std::byte>> files_;
  std::map<std::pair<int, int>, std::vector<float>> blocks_;
};

}  // namespace tcg::game
