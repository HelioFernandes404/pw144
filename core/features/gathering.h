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
#include "features/air_height.h"
#include "features/air_path.h"
#include "features/executor.h"
#include "features/navigator.h"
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
  AirLayers air;                          // trails and avoid zones drawn on the Route UI
  double radiusM = 30;                    // fallback: gather Mines this close to the path
  std::set<game::MineCategory> categories;
  std::map<game::MineCategory, double> weights;
  std::vector<DangerZone> dangers;  // Mines in them are never chosen; a death adds one (until a restart)
  double deathDangerM = 100;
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
  // Flight (re/notes/flight.md): a Mine farther than flyMinM is reached by air (takeoff, cruise,
  // land within flyArriveM), then walked to. 0 = always walk. nav set by the Daemon.
  double flyMinM = 0;
  double flyAltitudeM = 60;
  double flyArriveM = 8;
  // With the map's heights (stayAirborne): cruise flyClearanceM over the highest ground of the leg
  // instead of flyAltitudeM over the last Mine, and give the gather order as soon as the straight
  // way down to the Mine is clear: the Client flies it diagonally (live, 2026-12-22). 0 = off.
  double flyClearanceM = 0;
  double descentRangeM = 80;  // objects are visible ~100 m away
  double descentMarginM = 8;  // over the ground on the way down...
  // Hit in a low flight (it died so at 25 m up, 2026-12-22): fly flyAltitudeM up for highAfterHitMs,
  // and give no gather order for calmMs, nor with HP under recoverBelow until it is over recoverAbove.
  std::int64_t highAfterHitMs = 30'000;
  std::int64_t calmMs = 10'000;
  double recoverBelow = 0.5, recoverAbove = 0.8;
  double rampMarginM = 5;    // over the ground on a diagonal climb, after descentNearM
  double descentNearM = 25;  // ...except this close to the Mine
  GroundHeight ground;       // set by the Daemon
  std::int64_t landRetryMs = 5000;
  int landTries = 3;
  // Never land (the user's way, 2026-12-22): fly the whole Route; at a Mine the gather order itself
  // brings the character down to it in flight, then it climbs and flies on. Needs flyMinM > 0.
  bool stayAirborne = false;
  std::int64_t airGatherStartMs = 30000;  // (unused; kept for config compatibility)
  std::int64_t gatherStallMs = 5000;      // not 0.3 m closer and not gathering this long: order again
  int gatherMaxSends = 4;                 // orders without ever gathering -> no_gather_action
  std::int64_t gatherSettleMs = 3000;     // action ended, Mine still there this long: order again
  int gatherMaxResumes = 3;
  std::int64_t gatherCapMs = 120'000;  // safety net only
  std::int64_t flyRetryMs = 15000;     // a failed takeoff: walk this long before flying again
  std::int64_t airConfirmMs = 3000;    // in the air this long (not a jump/fall) before landing
  // Attacked on the ground (HP dropped): fly up, hover evadeHoverMs, land, go back to the Mine.
  // 0 = off. After evadeMax evades on one Mine it is given up (not counted against it).
  std::int64_t evadeHoverMs = 0;
  int evadeMax = 3;                       // 0: the first hit gives the Mine up at once, off to another
  std::int64_t attackedHoldMs = 600'000;  // a Mine given up to its monsters stays out of the plan this long
  // What a flight costs, for the planner (measured on account 2, 2026-12-21: 341 m in 57 s, 95 m in 22 s).
  double flySpeedMps = 7;
  double flyOverheadS = 8;     // takeoff and climb
  double flyLegS = 2;          // each further leg round an avoid zone
  double flyGatherS = 17;      // coming down to the Mine and gathering it
  double climbSpeedMps = 7.5;  // with heights: up, along and down all fly at this speed (live, 2026-12-22)
  double gatherOnlyS = 10;     // with heights the way down is counted apart
  Navigator* nav = nullptr;
};

// One observation of the Client, assembled by the Daemon each tick.
struct WorldView {
  std::optional<game::HostState> host;
  std::optional<game::ActionState> action;
  std::optional<std::vector<game::Mine>> mines;      // nearby objects
  std::optional<std::vector<MapCandidate>> mapList;  // fresh server list; nullopt = unavailable
  std::optional<game::Motion> motion;
  std::optional<int> hp;
  std::optional<int> maxHp;
};

class GatheringEngine {
 public:
  enum class Phase { Stopped, Paused, Planning, Traveling, Waiting, Approaching, Gathering, Patrolling, Evading };

  GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);
  GatheringEngine(const GatheringEngine&) = delete;  // the planner calls back into this object
  GatheringEngine& operator=(const GatheringEngine&) = delete;

  void start();
  void stop(const std::string& reason = "stopped");
  // While paused (Challenge open, not in world) no command is sent; resuming re-plans.
  void setPaused(bool paused);
  // The character died here: its Mines are left alone from now on.
  void died(const platform::Vec3& at);
  void tick(const WorldView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int gathered() const { return totalGathered_; }
  int failed() const { return totalFailed_; }
  const RouteConfig& config() const { return c_; }
  void setNavigator(Navigator* nav) { c_.nav = nav; }
  void setGround(GroundHeight ground) { c_.ground = std::move(ground); }
  // Trails and avoid zones changed on the Route UI: the next flight uses them.
  void setAirLayers(AirLayers air) { c_.air = std::move(air); }
  void setWaypoints(std::vector<platform::Vec3> waypoints) {
    c_.waypoints = std::move(waypoints);
    if (waypoint_ >= c_.waypoints.size()) waypoint_ = 0;
  }

 private:
  struct Target {
    game::Mine mine;
    std::optional<MapKey> key;
    std::string attemptId;
    std::int64_t startedMs = 0;
    std::int64_t gatherSentMs = 0;
    int gatherSends = 0;
    bool seenGather = false;
    // Progress, not a clock (2026-12-22): coming closer resets the stall; a gather that stopped
    // with the Mine still there is re-ordered.
    double bestDist = 1e9;
    std::int64_t progressMs = 0;
    std::int64_t actionEndMs = 0;  // the gather action ended (0 = running or never seen)
    int resumes = 0;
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
  // A flight leg toward (x, z) when it is farther than flyMinM. true: the tick is handled (in the
  // air, or the flight just failed: failed set). false: on the ground, walk as usual.
  bool flyLeg(const game::HostState& host, double x, double z, bool& failed);
  void cancelFlight(bool land = true);
  void startLeg(const game::HostState& host);
  double cruiseBaseY(double fromY) const;
  double cruiseY(Point2 from, double fromY, const AirPoint& to) const;
  bool lowFlight() const { return c_.stayAirborne && c_.flyClearanceM > 0; }
  bool hitWithin(std::int64_t ms) const { return clock_.monoMs() - lastHitMs_ < ms; }
  // Not safe to go down to a Mine: stay up and wait.
  bool stayUp() const { return lowFlight() && (recovering_ || hitWithin(c_.calmMs)); }
  // Has to stay up, but is down among the monsters.
  bool mustRise(const platform::Vec3& at, Point2 to) const;
  bool handleHit(const WorldView& view);
  void hitInFlight();
  bool descendToMine(const game::HostState& host, const std::vector<game::Mine>& mines, const MapCandidate& m);
  double travelSeconds(Point2 from, Point2 to) const;
  void evade(const game::HostState& host, int hp, int lost);
  void evading(const game::HostState& host);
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

  std::optional<game::Motion> motion_;
  double hostY_ = 0;
  std::int64_t lastHitMs_ = -1'000'000;
  bool recovering_ = false;  // HP too low to go down
  bool navUsed_ = false;
  double flyX_ = 0, flyZ_ = 0;
  std::int64_t lastLandMs_ = 0;
  int landTries_ = 0;
  double lastMineY_ = 0;
  std::vector<AirPoint> airPath_;  // the points of the flight under way, the last one the target
  std::size_t airLeg_ = 0;
  std::int64_t airSinceMs_ = 0;
  std::int64_t noFlyUntilMs_ = 0;
  std::optional<int> lastHp_;
  int evades_ = 0;  // on the current Mine
  Phase evadeFrom_ = Phase::Planning;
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
