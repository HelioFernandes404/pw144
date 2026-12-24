#pragma once
// Other players after the same Mines (the user's rule, 2026-12-23): a Mine someone stands at or reaches
// first is left to them at once, instead of flying there and waiting until it vanishes. Pure: no Client.
#include "features/route_planner.h"
#include "game/reader.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace tcg::features {

class Rivals {
 public:
  enum class Kind { Standing, Arriving };
  struct Rival {
    Kind kind = Kind::Standing;
    std::uint32_t id = 0;
    double distanceM = 0;  // from the Mine
    double etaS = 0;       // Arriving only
  };

  // The players in view, as often as they are read.
  void observe(const std::vector<game::OtherPlayer>& players, std::int64_t nowMs);
  // Who has the Mine. mineY: its height when known, else a player flying over it counts as being there.
  // ourEtaS: seconds until we are there, asked only when someone is on the way; empty = only who stands there.
  std::optional<Rival> at(Point2 mine, std::optional<double> mineY, std::int64_t nowMs,
                          const std::function<double()>& ourEtaS = {}) const;

  // A Mine was lost to a player here: the ones around cost more for a while.
  void lostAt(Point2 mine, std::int64_t nowMs);
  double extraSeconds(Point2 mine, std::int64_t nowMs) const;

  static const char* kindName(Kind k);

 private:
  struct Track {
    platform::Vec3 at;    // now
    platform::Vec3 rest;  // where it last stood still
    platform::Vec3 mark;  // where it was at markMs, for the speed
    std::int64_t seenMs = 0, restMs = 0, markMs = 0;
    double vx = 0, vz = 0;
  };
  struct Loss {
    Point2 at;
    std::int64_t ms;
  };

  std::map<std::uint32_t, Track> tracks_;
  std::vector<Loss> losses_;
};

}  // namespace tcg::features
