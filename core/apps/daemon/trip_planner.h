#pragma once
// Route searches off the tick. A plan over the real terrain can take seconds and one to another island
// most of a minute, so a thread of its own does each: the tick asks, gets "not yet" and asks again.
// Found live on 2026-12-22: searched inside the tick, one Task's site froze the Daemon for 14 minutes.
#include "features/navigator.h"
#include "features/quest/config.h"
#include "game/movemap.h"
#include "game/terrain.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace tcg::daemon {

inline constexpr float kWaterLevel = 216;  // sea surface around the start islands (live probe); per map later

using Legs = std::vector<features::NavLeg>;

struct TripRequest {
  float ax = 0, az = 0, bx = 0, bz = 0;
  std::vector<game::Hazard> avoid;
  bool same(const TripRequest& o) const;
};

// One search at a time on its own thread.
class BackgroundSearch {
 public:
  using Fn = std::function<Legs(const TripRequest&, const std::function<bool()>& stop)>;
  // maxMs: a search still running then has found nothing.
  BackgroundSearch(Fn search, std::int64_t maxMs);
  ~BackgroundSearch();  // gives up the search in course
  BackgroundSearch(const BackgroundSearch&) = delete;
  BackgroundSearch& operator=(const BackgroundSearch&) = delete;

  // The answer to `r`, waited for at most waitMs; nullopt: not yet. Another request drops the last one.
  std::optional<Legs> ask(const TripRequest& r, std::int64_t waitMs);

 private:
  void loop();

  Fn search_;
  std::int64_t maxMs_;
  std::mutex mu_;
  std::condition_variable wake_, ready_;
  std::optional<TripRequest> wanted_;
  Legs found_;
  bool done_ = false, quit_ = false;
  std::atomic<bool> drop_{false};
  std::thread thread_;
};

struct TripLimits {
  std::int64_t waitMs = 40;  // most a tick waits: enough for the short plans of a hunt
  std::int64_t planMs = 20'000, crossingMs = 20'000;
};

class TripPlanner {
 public:
  // Something stands on the ground there (TerrainRouteOptions::solid), given the ground height; asked from
  // the search threads.
  using Solid = std::function<bool(float x, float z, float ground)>;
  // `world`: maps/world of the install. `moves`: the caller's own, used in its thread only.
  TripPlanner(const std::filesystem::path& world, std::shared_ptr<game::MoveMap> moves, TripLimits limits = {}, Solid solid = {});

  // Movemap (buildings included) when both ends share an island, else the terrain (swims to beaches).
  // nullopt: still searching, ask again with the same points.
  std::optional<Legs> plan(const TripRequest& r) { return trips_.ask(r, limits_.waitMs); }
  // Another island that a planned trip gets to; searched once per pair of islands. False while
  // it is not known: deciding() tells the two apart.
  bool crossable(const features::QuestPoint& a, const features::QuestPoint& b);
  bool deciding() const;

 private:
  // Islands a swim was planned between: one landing serves every point of both islands.
  struct Crossing {
    float ax, az, bx, bz;
    bool ok;
  };
  struct Maps {
    game::MoveMap moves;
    game::Terrain terrain;
    explicit Maps(const std::filesystem::path& world) : moves(world / "movemap"), terrain(world) {}
  };
  Legs search(Maps& maps, const TripRequest& r, const std::function<bool()>& stop);
  std::vector<Crossing> crossings();

  TripLimits limits_;
  Solid solid_;
  std::shared_ptr<game::MoveMap> moves_;
  std::mutex mu_;
  std::vector<Crossing> crossings_;
  std::optional<TripRequest> asked_;  // the crossing being searched
  std::optional<std::chrono::steady_clock::time_point> unknownAt_;
  BackgroundSearch trips_, islands_;  // last: their threads end first
};

}  // namespace tcg::daemon
