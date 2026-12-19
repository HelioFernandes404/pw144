#pragma once
// Walkable-cell maps (maps\<map>\movemap\r<a>_<b>-c<c>_<d>-l0.prmap) and their islands.
// File: {u32 1, u32 size, u32 row bytes, u32 rows, u32 width, u32 height, f32 cell 1.0}, then
// 1 bit per 1 m cell (LSB first), row 0 at the SOUTH edge. The name gives the 1024 m blocks:
// x0 = c * 1024 - 4096, north edge z = 5632 - r * 1024. See re/notes/quests.md.
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace tcg::game {

// A place to keep out of (pit, wall, drop edge) learned while walking: a circle.
struct Hazard {
  float x = 0, z = 0, r = 0;
  std::int64_t seenS = 0;  // unix seconds it was learned (0: just now); old ones expire
};

struct MoveRegion {
  float x0 = 0, zTop = 0;  // west and north edges
  int width = 0, height = 0;
  std::vector<std::uint32_t> island;  // per cell: 0 = not walkable, else connected-component id
  std::vector<std::size_t> sizes;     // cells per island id (index 0 unused); filled on first use
  // Island of the walkable cell nearest (x, z) within snapM, or 0.
  std::uint32_t islandAt(float x, float z, int snapM = 15) const;
  bool contains(float x, float z) const;
  // Islands of the walkable cells within snapM of (x, z).
  std::vector<std::uint32_t> islandsNear(float x, float z, int snapM = 15) const;
  // Walkable route from a to b (8-connected A*, ends snapped within snapM), as waypoints about
  // stepM apart ending at b's cell; empty when there is none.
  // Cells inside an avoid circle are not walked through (the start may lie in one).
  std::vector<std::pair<float, float>> route(float ax, float az, float bx, float bz, int snapM = 15, int stepM = 15,
                                             const std::vector<Hazard>& avoid = {}) const;
};

// Parses one .prmap; nullopt on a bad header. origin from the file name.
std::optional<MoveRegion> parseMoveRegion(std::span<const std::byte> data, float x0, float zTop);

class MoveMap {
 public:
  explicit MoveMap(const std::filesystem::path& dir);
  // Whether walking from a to b stays on one island. nullopt when a lies on no known region.
  std::optional<bool> connected(float ax, float az, float bx, float bz);
  // Walking route within one region file; empty when none (or either end is outside it).
  std::vector<std::pair<float, float>> route(float ax, float az, float bx, float bz, const std::vector<Hazard>& avoid = {});
  // Whether (x, z) lies in a region file (the movemap knows the ground there).
  bool covers(float x, float z) { return region(x, z) != nullptr; }
  // Whether the 1 m cell at (x, z) is walkable; nullopt outside the regions.
  std::optional<bool> walkable(float x, float z);
  // Cells (about m2) of the island the cell at (x, z) belongs to: 0 = not walkable, nullopt outside
  // the regions. Small ones are ledges on cliffs, not places to land.
  std::optional<std::size_t> islandSize(float x, float z);
  // Whether the 2 m cell centred at (x, z) holds walkable ground of a real island (not a ledge):
  // any of its four 1 m cells, so that narrow roads are not lost. nullopt outside the regions.
  std::optional<bool> land(float x, float z);

 private:
  struct File {
    std::filesystem::path path;
    float x0, zTop, width, height;
  };
  const MoveRegion* region(float x, float z);
  std::vector<File> files_;
  std::map<std::size_t, std::unique_ptr<MoveRegion>> loaded_;  // file index -> labelled region (most recent only)
};

}  // namespace tcg::game
