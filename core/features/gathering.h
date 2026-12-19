#pragma once
// Route + Gathering state machine (GLOSSARY: Route, Route Area, Route Session, Mine, Gathering;
// docs/design/phase-0.3.md).
//
// Normal mode: the planner picks a Mine of the Route Area from the server's map list; the
// character travels to it, matches it with the nearby object list (the object id is needed to
// gather) and gathers. With no Mine available it waits next to the one that respawns first.
// Fallback (map list unavailable): patrol the Route Waypoints and gather Mines within the radius.
// Success = gather action seen in the action manager AND the Mine vanished while the character
// stood within 6 m of it (re/notes/action-manager.md).
#include "features/executor.h"
#include "features/route_planner.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tcg::features {

struct RouteConfig {
  std::vector<Point2> area;               // Route Area polygon; empty = no bound
  std::vector<platform::Vec3> waypoints;  // fallback patrol; y ignored
  double radiusM = 30;                    // fallback: gather Mines this close to the path
  std::set<game::MineCategory> categories;
  std::map<game::MineCategory, double> weights;
  std::set<std::uint32_t> mineTids;  // non-empty: gather only these Mine types
  std::int64_t mapRefreshMs = 30'000;
  double waypointReachedM = 3;
  double gatherRangeM = 2.5;
  double vanishRangeM = 6;
  double objectMatchM = 8;     // map entry ↔ object of the same tid
  double approachStartM = 25;  // objects are visible ~100 m away; approach only from here
  double arrivedM = 5;         // at the map position: the object must be visible by now
  std::int64_t notThereMs = 3000;
  std::int64_t goneHoldMs = 90'000;
  double minTravelSpeedMps = 1.5;      // slower than this (plus 30 s) = unreachable
  std::int64_t noProgressMs = 12'000;  // not 1 m closer for this long = unreachable
  double unreachableClusterM = 40;     // drop every Mine this close to an unreachable one
  std::int64_t unreachableHoldMs = 30 * 60'000;
  std::int64_t reissueMs = 3000;
  std::int64_t approachTimeoutMs = 25000;
  std::int64_t gatherStartTimeoutMs = 5000;
  std::int64_t gatherTimeoutMs = 20000;
  std::int64_t waypointStuckMs = 30000;
  int failuresToSkipMine = 2;
  std::int64_t skipMineMs = 10 * 60'000;
};

// One observation of the Client, assembled by the Daemon each tick.
struct WorldView {
  std::optional<game::HostState> host;
  std::optional<game::ActionState> action;
  std::optional<std::vector<game::Mine>> mines;      // nearby objects
  std::optional<std::vector<MapCandidate>> mapList;  // fresh server list; nullopt = unavailable
};

class GatheringEngine {
 public:
  enum class Phase { Stopped, Paused, Planning, Traveling, Waiting, Approaching, Gathering, Patrolling };

  GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void start();
  void stop(const std::string& reason = "stopped");
  // While paused (Challenge open, not in world) no command is sent; resuming re-plans.
  void setPaused(bool paused);
  void tick(const WorldView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int gathered() const { return totalGathered_; }
  int failed() const { return totalFailed_; }
  const RouteConfig& config() const { return c_; }

 private:
  struct Target {
    game::Mine mine;
    std::optional<MapKey> key;
    std::string attemptId;
    std::int64_t startedMs = 0;
    std::int64_t gatherSentMs = 0;
    int gatherSends = 0;
    bool seenGather = false;
  };

  void plan(const game::HostState& host, const std::vector<MapCandidate>& list);
  void travel(const game::HostState& host, const std::vector<game::Mine>& mines, const std::vector<MapCandidate>& list);
  void wait(const game::HostState& host, const std::vector<game::Mine>& mines, const std::vector<MapCandidate>& list);
  void patrol(const game::HostState& host, const std::vector<game::Mine>& mines);
  void approach(const game::HostState& host, const std::vector<game::Mine>& mines);
  void gather(const game::HostState& host, const std::vector<game::Mine>& mines, const game::ActionState& action);
  void beginGathering(const game::HostState& host, const game::Mine& mine, std::optional<MapKey> key);
  std::optional<game::Mine> nearbyMine(const game::HostState& host, const std::vector<game::Mine>& mines) const;
  const game::Mine* matchObject(const std::vector<game::Mine>& mines, const MapCandidate& c) const;
  void fail(const std::string& reason, bool countAgainstMine);
  void succeed();
  void afterAttempt();
  void exclude(const MapKey& key, std::int64_t forMs);
  std::set<MapKey> excluded() const;
  void observeRespawns(const std::vector<MapCandidate>& list);
  void sendMove(const platform::Vec3& to, bool force);
  const std::vector<game::Mine>* minesFor(const WorldView& view);
  Phase idlePhase() const { return patrolMode_ ? Phase::Patrolling : Phase::Planning; }

  RouteConfig c_;
  PlannerConfig planner_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Phase phase_ = Phase::Stopped;
  Phase resumePhase_ = Phase::Planning;
  bool patrolMode_ = false;
  std::string sessionId_;
  std::int64_t sessionStartMs_ = 0;
  int sessionGathered_ = 0, sessionFailed_ = 0;
  int totalGathered_ = 0, totalFailed_ = 0;

  std::optional<Plan> plan_;
  std::int64_t planMs_ = 0;
  std::int64_t arrivedMs_ = 0;
  double bestPlanDist_ = 1e9;
  std::int64_t planProgressMs_ = 0;

  std::size_t waypoint_ = 0;
  std::int64_t lastMoveMs_ = 0;
  platform::Vec3 lastMoveTo_{};
  double bestWaypointDist_ = 1e9;
  std::int64_t waypointProgressMs_ = 0;

  std::optional<Target> target_;
  std::map<std::uint32_t, int> failures_;            // object id -> failures
  std::map<std::uint32_t, std::int64_t> skipUntil_;  // object id -> mono ms
  std::map<MapKey, std::int64_t> excludedUntil_;     // map entry -> mono ms
  std::map<MapKey, std::int64_t> gatheredAt_;        // awaiting its respawn deadline
  std::vector<game::Mine> lastMines_;
  std::int64_t lastMinesMs_ = 0;
  std::uint64_t attemptSeq_ = 0;
};

}  // namespace tcg::features
