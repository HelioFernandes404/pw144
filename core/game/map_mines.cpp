#include "game/map_mines.h"

#include <algorithm>
#include <cmath>

namespace tcg::game {

std::optional<MapMines> readMapMines(const platform::Memory& m, std::uint32_t world) {
  auto valid = m.get<std::uint8_t>(mapmat::valid);
  auto worldId = m.u32(mapmat::world_id);
  auto count = m.get<std::int32_t>(mapmat::count);
  auto typeCount = m.get<std::int32_t>(mapmat::type_count);
  if (!valid || !worldId || !count || !typeCount) return std::nullopt;
  MapMines r;
  r.valid = *valid == 1;
  r.worldId = *worldId;
  if (world) r.currentWorld = m.u32(world + mapmat::world_current_id).value_or(0);
  r.lastFrameMs = m.get<std::int32_t>(mapmat::last_frame_ms).value_or(0);
  r.lastRequestMs = m.get<std::int32_t>(mapmat::last_request_ms).value_or(0);
  int n = std::clamp(*count, 0, mapmat::max_entries);
  int types = std::clamp(*typeCount, 0, 128);
  r.mines.reserve(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) {
    std::uint32_t e = mapmat::entries + mapmat::entry_size * static_cast<std::uint32_t>(i);
    auto x = m.get<std::int16_t>(e);
    auto z = m.get<std::int16_t>(e + 2);
    auto t = m.get<std::int16_t>(e + 4);
    auto dl = m.get<std::int32_t>(e + 8);
    if (!x || !z || !t || !dl) return std::nullopt;
    MapMine mm{*x, *z, 0, *dl};
    if (*t >= 0 && *t < types) mm.tid = m.u32(mapmat::types + mapmat::type_size * static_cast<std::uint32_t>(*t)).value_or(0);
    r.mines.push_back(mm);
  }
  return r;
}

std::array<int, 4> mapRequestRect(const std::array<int, 4>& want, double x, double z, int maxSide) {
  std::array<int, 4> r = want;
  for (int axis = 0; axis < 2; ++axis) {
    int lo = want[axis], hi = want[axis + 2];
    if (hi - lo <= maxSide) continue;
    int c = static_cast<int>(std::lround(axis == 0 ? x : z));
    int start = std::clamp(c - maxSide / 2, lo, hi - maxSide);
    r[axis] = start;
    r[axis + 2] = start + maxSide;
  }
  return r;
}

}  // namespace tcg::game
