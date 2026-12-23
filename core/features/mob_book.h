#pragma once
// What each kind of monster does to a gather (the user's rule, 2026-12-23): some hits cancel it, others do
// not and the Mine can be finished under them. Learned from every hit during a gather with one attacker in
// sight; kept between runs. Pure: the Daemon reads and writes the file.
#include "features/route_planner.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace tcg::features {

class MobBook {
 public:
  enum class Kind { Unknown, Harmless, Cancels };
  struct Hit {
    int lost = 0;
    bool cancelled = false;
    double distanceM = 0;  // from the Mine
    bool homeKnown = false, livesThere = false;
  };
  struct Record {
    int cancels = 0, borne = 0;  // hits during a gather
    int lostSum = 0, lostMax = 0;
    double farthestM = 0;
    int homes = 0, livesThere = 0;      // hits by one whose home was known; of those, home in reach of the Mine
    int resets = 0, resetGathered = 0;  // waited out, and the Mine gathered then
    int hits() const { return cancels + borne; }
  };

  void hit(std::uint32_t tid, const Hit& h);
  void reset(std::uint32_t tid, bool gathered);
  Kind kind(std::uint32_t tid) const;
  // Of all the resets, how many ended in a gather; starts near the 80% it is worth.
  double resetChance() const;

  // The Mines with monsters living beside them, and how their visits ended.
  struct Place {
    std::set<std::uint32_t> guards;  // kinds seen at home in reach of the Mine
    int tries = 0, lost = 0;         // visits; of those, lost to a monster
  };
  void livesBy(const MapKey& mine, std::uint32_t tid) { places_[mine].guards.insert(tid); }
  void visited(const MapKey& mine, bool lost);  // only of a Mine with guards
  // Seconds a Mine is expected to cost on top, for the visits lost there: 0 without a kind that cancels.
  double guardedSeconds(const MapKey& mine) const;
  const std::map<MapKey, Place>& places() const { return places_; }

  const std::map<std::uint32_t, Record>& records() const { return records_; }

  std::string dump() const;
  bool parse(std::string_view text);  // false: not a book, left empty

  static const char* kindName(Kind k);

 private:
  std::map<std::uint32_t, Record> records_;
  std::map<MapKey, Place> places_;
};

}  // namespace tcg::features
