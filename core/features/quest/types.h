#pragma once
// What Auto Quest, TK and the Daemon share about Tasks: points in the world and the kills one asks for.
#include "game/reader.h"
#include "platform/memory.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace tcg::features {

struct QuestPoint {
  float x = 0, y = 0, z = 0;
  bool operator==(const QuestPoint&) const = default;
};

// What Auto Farm must do for the current kill task.
struct HuntRequest {
  std::uint32_t task = 0;
  double x = 0, z = 0, radiusM = 0;
  std::set<std::uint32_t> tids;
  std::vector<QuestPoint> stops;          // walk a loop over these spawns; empty: stay at x, z
  double rangeM = 0;                      // and fight what is seen this close to the character
  std::map<std::uint32_t, int> points{};  // public quest: contribution of a kill, to choose the target
  bool shared = false;                    // public quest: hit what others fight too, everyone who does gets a share
  bool operator==(const HuntRequest&) const = default;
};

inline double distanceTo(const platform::Vec3& a, const QuestPoint& p) { return std::hypot(a.x - p.x, a.z - p.z); }

// Units of item `tid` in `items`.
inline int itemCount(std::uint32_t tid, const std::vector<game::InventoryItem>& items) {
  int n = 0;
  for (const auto& it : items)
    if (it.tid == tid) n += it.count;
  return n;
}

}  // namespace tcg::features
