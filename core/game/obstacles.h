#pragma once
// Buildings, rocks and bridges of a map: the convex collision hulls inside its models
// (litmodels\<map>\<N>\litmodel_<id>.bmd in litmodels.pck; re/notes/world-obstacles.md), and a grid
// with the height of their tops. Trees are not in it.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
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
  struct Span {
    float bottom = 0, top = 0;
  };
  // Where a vertical line at (x, z) is inside the solid.
  std::optional<Span> span(float x, float z) const;
  // Part of the way from a to b (0..1) at which the solid is entered; 0 when a is inside.
  std::optional<float> enter(const float (&a)[3], const float (&b)[3]) const;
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

// The whole solids, by block of the map: every floor over a point and what a straight line runs into,
// where ObstacleMap has only the highest top. Read from its file block by block.
class HullMap {
 public:
  static constexpr float kBlockM = 64;
  void add(const Hull& hull);
  bool save(const std::filesystem::path& path) const;
  static std::optional<HullMap> open(const std::filesystem::path& path);
  // Solid parts of the vertical line at (x, z), lowest first; parts that touch are one.
  std::vector<Hull::Span> levels(float x, float z) const;
  // Metres from a to the first solid on the way to b; nullopt when the way is clear.
  std::optional<float> hit(const float (&a)[3], const float (&b)[3]) const;

 private:
  static constexpr int kCols = 128, kRows = 176;  // 8192 x 11264 m from (-4096, -5632)
  using Block = std::vector<Hull>;
  const Block& block(int index) const;
  std::filesystem::path path_;
  std::vector<std::uint64_t> offsets_;  // of each block in the file, and its end
  mutable std::map<int, Block> blocks_;
};

struct ObstacleStats {
  std::size_t models = 0, withHulls = 0, hulls = 0;
};
// Reads every model of `map` out of the Client's litmodels.pck (and its .pkx).
ObstacleMap buildObstacles(const std::filesystem::path& clientDir, const char* map, ObstacleStats* stats = nullptr,
                           HullMap* solids = nullptr);

}  // namespace tcg::game
