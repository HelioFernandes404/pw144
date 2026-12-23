#pragma once
// Buildings, rocks and bridges of a map: the convex collision hulls inside its models
// (litmodels\<map>\<N>\litmodel_<id>.bmd in litmodels.pck; re/notes/world-obstacles.md), and a grid
// with the height of their tops. Trees are not in it.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace tcg::game {

// A convex solid in world coordinates: the points with normal . p <= dist for every plane.
struct Hull {
  struct Plane {
    float nx = 0, ny = 0, nz = 0, dist = 0;
  };
  float min[3] = {}, max[3] = {};
  std::vector<Plane> planes;
  // Top of the solid over (x, z); nullopt beside it.
  std::optional<float> top(float x, float z) const;
};

// Every collision hull of one .bmd file (none in a model one walks through).
std::vector<Hull> parseModelHulls(std::span<const std::byte> bmd);

// Highest obstacle top per cell, over the whole map. Cells without one read as nullopt.
class ObstacleMap {
 public:
  static constexpr float kCellM = 2;
  ObstacleMap(float x0 = -4096, float z0 = -5632, int cols = 4096, int rows = 5632);
  void add(const Hull& hull);
  std::optional<float> top(float x, float z) const;
  std::size_t covered() const;  // cells with an obstacle
  // Sparse file (blocks of 32 x 32 cells). load: nullopt when missing or malformed.
  bool save(const std::filesystem::path& path) const;
  static std::optional<ObstacleMap> load(const std::filesystem::path& path);

 private:
  float x0_, z0_;
  int cols_, rows_;                  // multiples of kBlock
  static constexpr int kBlock = 32;  // cells
  float* cell(int col, int row, bool create);
  const float* cell(int col, int row) const;
  std::vector<std::vector<float>> blocks_;  // kBlock x kBlock heights; empty: no obstacle in it
};

struct ObstacleStats {
  std::size_t models = 0, withHulls = 0, hulls = 0;
};
// Reads every model of `map` out of the Client's litmodels.pck (and its .pkx).
ObstacleMap buildObstacles(const std::filesystem::path& clientDir, const char* map, ObstacleStats* stats = nullptr);

}  // namespace tcg::game
