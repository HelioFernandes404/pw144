#pragma once
// The monsters round a Mine (the user's rule, 2026-12-23): one that lives beside it makes the Mine not
// worth insisting on; one lured there from farther away goes home when the character is out of reach, and
// the Mine is tried once more. Recorded live (re/notes/monster-chase.md). Pure: no Client.
#include "features/route_planner.h"
#include "game/reader.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace tcg::features {

class Guards {
 public:
  // Where the attackers live, seen from the Mine. Unknown: none seen at home before it attacked.
  enum class Home { Unknown, Far, Near };

  // The monsters in view, as often as they are read. selfId: the character's id.
  void observe(const std::vector<game::Monster>& monsters, std::uint32_t selfId, std::int64_t nowMs);
  struct Attacker {
    std::uint32_t tid = 0;
    double distanceM = 0;  // from the Mine
    Home home = Home::Unknown;
  };
  // Those near the Mine with the character as target now (withinMs 0) or in the last withinMs. Now means
  // that a hit is about to come.
  std::vector<Attacker> attackers(Point2 mine, std::int64_t nowMs, std::int64_t withinMs = 0) const;
  // Of those that had it as target in the last seconds; one that lives near decides.
  Home home(Point2 mine, std::int64_t nowMs) const;
  // One that attacked lately still stands with the Mine in reach.
  bool standing(Point2 mine, std::int64_t nowMs) const;

  // One, anywhere in view, had the character as target in the last withinMs.
  bool anyAttacks(std::int64_t nowMs, std::int64_t withinMs) const;
  // The kinds seen at home in reach of the Mine.
  std::set<std::uint32_t> living(Point2 mine) const;

  static const char* homeName(Home h);

 private:
  struct Track {
    std::uint32_t tid = 0;
    platform::Vec3 at;
    std::optional<platform::Vec3> home;  // where it stood before it attacked
    bool attacking = false;
    std::int64_t seenMs = 0, attackMs = 0;  // attackMs 0: never attacked us
  };
  std::map<std::uint32_t, Track> tracks_;
};

}  // namespace tcg::features
