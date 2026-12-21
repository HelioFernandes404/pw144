#pragma once
#include "game/offsets.h"
// Mines the server lists on the world map (TC144 materiaismapa, re/notes/map-materials.md):
// position, tid and respawn deadline for every Mine of the requested map rectangle.
// Addresses are hypotheses until the live check promotes them to re/symbols.toml.
#include "platform/memory.h"

#include <array>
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

namespace mapmat {  // re/symbols.toml (generated offsets.h)
inline constexpr std::uint32_t valid = offsets::globals::map_mines_valid;
inline constexpr std::uint32_t world_id = offsets::globals::map_mines_world_id;
inline constexpr std::uint32_t count = offsets::globals::map_mines_count;
inline constexpr std::uint32_t entries = offsets::globals::map_mines_entries;
inline constexpr std::uint32_t entry_size = offsets::constants::map_mines::entry_size;
inline constexpr std::uint32_t types = offsets::globals::map_mine_types;
inline constexpr std::uint32_t type_size = offsets::constants::map_mines::type_size;
inline constexpr std::uint32_t type_count = offsets::globals::map_mine_type_count;
inline constexpr std::uint32_t last_frame_ms = offsets::globals::map_mines_last_frame_ms;
inline constexpr std::uint32_t last_request_ms = offsets::globals::map_mines_last_request_ms;
inline constexpr std::uint32_t world_current_id = offsets::world::world_id;
inline constexpr int max_entries = static_cast<int>(offsets::constants::map_mines::max_entries);
}  // namespace mapmat

// nullopt when the globals are unreadable. `world` is the current world object (0 = unknown).
std::optional<MapMines> readMapMines(const platform::Memory& m, std::uint32_t world);

// The rect to ask the server for (C2S 1120): `want` {x_min, z_min, x_max, z_max}, or a window of
// at most maxSide per side centered on (x, z) and kept inside `want` when `want` is wider. The
// server leaves a rect about 2300 m wide unanswered (re/notes/map-materials.md, runtime).
std::array<int, 4> mapRequestRect(const std::array<int, 4>& want, double x, double z, int maxSide = 2000);

}  // namespace tcg::game
