#pragma once
// Route + Gathering state machine (GLOSSARY: Route, Route Waypoint, Route Lap, Mine, Gathering).
// Walks the Route's waypoints in a loop; detours to the nearest eligible Mine within the
// radius, gathers it, then resumes towards the next waypoint without restarting the Lap.
// Success = gather action seen in the action manager AND the Mine vanished while the
// character stood within 6 m of it (re/notes/action-manager.md).
#include "features/executor.h"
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
  std::vector<platform::Vec3> waypoints;  // y ignored (ground height decided by the Client)
  double radiusM = 30;
  std::set<game::MineCategory> categories;
  double waypointReachedM = 3;
  double gatherRangeM = 2.5;
  double vanishRangeM = 6;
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
  std::optional<std::vector<game::Mine>> mines;
};

class GatheringEngine {
 public:
  enum class Phase { Stopped, Paused, Walking, Approaching, Gathering };

  GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void start();
  void stop();
  // While paused (Challenge open, not in world) no command is sent; resuming re-plans.
  void setPaused(bool paused);
  void tick(const WorldView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int gathered() const { return totalGathered_; }
  int failed() const { return totalFailed_; }

 private:
  struct Target {
    game::Mine mine;
    std::string attemptId;
    std::int64_t startedMs = 0;
    std::int64_t gatherSentMs = 0;
    int gatherSends = 0;
    bool seenGather = false;
    double lastDistance = 1e9;
  };

  void beginLap();
  void walk(const game::HostState& host, const std::vector<game::Mine>& mines);
  void approach(const game::HostState& host, const std::vector<game::Mine>& mines, const game::ActionState& action);
  void gather(const game::HostState& host, const std::vector<game::Mine>& mines, const game::ActionState& action);
  std::optional<game::Mine> pickMine(const game::HostState& host, const std::vector<game::Mine>& mines) const;
  void fail(const std::string& reason, bool countAgainstMine);
  void succeed();
  void sendMove(const platform::Vec3& to, bool force);
  const std::vector<game::Mine>* minesFor(const WorldView& view);

  RouteConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Phase phase_ = Phase::Stopped;
  Phase resumePhase_ = Phase::Walking;
  std::size_t waypoint_ = 0;
  std::string lapId_;
  std::int64_t lapStartMs_ = 0;
  int lapGathered_ = 0, lapFailed_ = 0;
  int totalGathered_ = 0, totalFailed_ = 0;
  std::int64_t lastMoveMs_ = 0;
  platform::Vec3 lastMoveTo_{};
  double bestWaypointDist_ = 1e9;
  std::int64_t waypointProgressMs_ = 0;
  std::optional<Target> target_;
  std::map<std::uint32_t, int> failures_;            // mine id -> failures
  std::map<std::uint32_t, std::int64_t> skipUntil_;  // mine id -> mono ms
  std::vector<game::Mine> lastMines_;
  std::int64_t lastMinesMs_ = 0;
  std::uint64_t attemptSeq_ = 0;
};

}  // namespace tcg::features
