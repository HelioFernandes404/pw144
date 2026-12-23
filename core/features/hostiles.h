#pragma once
// Players who attack the character (death of 2026-12-23 16:58, re/notes/players.md): kept away from for a while,
// never fought. Pure: no Client.
#include "features/route_planner.h"
#include "game/reader.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace tcg::features {

class Hostiles {
 public:
  struct Near {
    std::uint32_t id = 0;
    double distanceM = 0;
  };

  void observe(const std::vector<game::OtherPlayer>& players, std::uint32_t selfId, std::int64_t nowMs);
  // HP was lost with no monster after us: whoever has us as target close by did it, and is hostile from now on.
  std::optional<Near> struck(const platform::Vec3& self, std::int64_t nowMs);
  // The nearest hostile in view, when close enough to attack soon.
  std::optional<Near> closeTo(const platform::Vec3& self, std::int64_t nowMs) const;
  // A hostile was last seen round here.
  bool holds(Point2 place, std::int64_t nowMs) const;
  bool struckWithin(std::int64_t ms, std::int64_t nowMs) const { return struckMs_ && nowMs - struckMs_ <= ms; }
  int count(std::int64_t nowMs) const;

 private:
  struct Track {
    platform::Vec3 at;
    std::int64_t seenMs = 0, targetsUsMs = 0, hostileUntilMs = 0;  // 0: never
  };
  std::map<std::uint32_t, Track> tracks_;
  std::int64_t struckMs_ = 0;
};

}  // namespace tcg::features
