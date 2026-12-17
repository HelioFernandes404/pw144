#pragma once
// Mines the server lists on the world map (TC144 materiaismapa, re/notes/map-materials.md):
// position, tid and respawn deadline for every Mine of the requested map rectangle.
// Addresses are hypotheses until the live check promotes them to re/symbols.toml.
#include "platform/memory.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace tcg::game {

struct MapMine {
  int x = 0, z = 0;             // whole world metres
  std::uint32_t tid = 0;        // 0 when the type index is out of range
  std::int32_t deadlineMs = 0;  // client clock; 0 = available now
};

struct MapMines {
  bool valid = false;              // a list arrived and was not reset
  std::uint32_t worldId = 0;       // world the list belongs to
  std::uint32_t currentWorld = 0;  // world+0x90
  std::int32_t lastFrameMs = 0;    // client clock at the last map frame (map open)
  std::int32_t lastRequestMs = 0;  // client clock at the last C2S request
  std::vector<MapMine> mines;
};

namespace mapmat {
inline constexpr std::uint32_t valid = 0x0112d3d3;
inline constexpr std::uint32_t world_id = 0x0112d484;
inline constexpr std::uint32_t count = 0x0112d50c;
inline constexpr std::uint32_t entries = 0x0112d510;  // stride 0xc
inline constexpr std::uint32_t entry_size = 0xc;
inline constexpr std::uint32_t types = 0x010d5090;  // stride 0x18, +0 tid
inline constexpr std::uint32_t type_size = 0x18;
inline constexpr std::uint32_t type_count = 0x0113b64c;
inline constexpr std::uint32_t last_frame_ms = 0x010d506c;
inline constexpr std::uint32_t last_request_ms = 0x010d5068;
inline constexpr std::uint32_t world_current_id = 0x90;  // offset in the world object
inline constexpr int max_entries = 1600;
}  // namespace mapmat

// nullopt when the globals are unreadable. `world` is the current world object (0 = unknown).
std::optional<MapMines> readMapMines(const platform::Memory& m, std::uint32_t world);

}  // namespace tcg::game
