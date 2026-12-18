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

struct MoveRegion {
  float x0 = 0, zTop = 0;  // west and north edges
  int width = 0, height = 0;
  std::vector<std::uint32_t> island;  // per cell: 0 = not walkable, else connected-component id
  // Island of the walkable cell nearest (x, z) within snapM, or 0.
  std::uint32_t islandAt(float x, float z, int snapM = 15) const;
  bool contains(float x, float z) const;
  // Islands of the walkable cells within snapM of (x, z).
  std::vector<std::uint32_t> islandsNear(float x, float z, int snapM = 15) const;
  // Walkable route from a to b (8-connected A*, ends snapped within snapM), as waypoints about
  // stepM apart ending at b's cell; empty when there is none.
  std::vector<std::pair<float, float>> route(float ax, float az, float bx, float bz, int snapM = 15, int stepM = 15) const;
};

// Parses one .prmap; nullopt on a bad header. origin from the file name.
std::optional<MoveRegion> parseMoveRegion(std::span<const std::byte> data, float x0, float zTop);

class MoveMap {
 public:
  explicit MoveMap(std::filesystem::path dir);
  // Whether walking from a to b stays on one island. nullopt when a lies on no known region.
  std::optional<bool> connected(float ax, float az, float bx, float bz);
  // Walking route within one region file; empty when none (or either end is outside it).
  std::vector<std::pair<float, float>> route(float ax, float az, float bx, float bz);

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
