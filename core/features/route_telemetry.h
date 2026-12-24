#pragma once
// Route Telemetry: one record per Mine tried and one per attack, for offline analysis of the Route
// (scripts/route-report). It only watches: the event stream says what the engine did, the ticks say
// what it cost (metres flown, HP lost) and which monsters stood near. No effect on the Route.
#include "features/damage_ticks.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tcg::features {

class RouteTelemetry {
 public:
  // Asked only when a hit is reported: a walk through the monster table is not for every tick.
  using Monsters = std::function<std::optional<std::vector<game::Monster>>()>;

  RouteTelemetry(observability::EventBus& bus, const platform::Clock& clock) : bus_(bus), clock_(clock) {}

  // Before the engine's tick: the hit is counted before the engine gives the Mine up for it.
  void tick(const std::optional<game::HostState>& host, std::optional<int> hp, const Monsters& monsters);
  // Every event of the bus. Emits nothing itself: it runs inside another event's publish.
  void observe(std::string_view event, const nlohmann::json& fields);
  // After the engine's tick: emits what observe() finished.
  void flush();

 private:
  struct Visit {
    std::string sessionId, decisionId;
    std::uint32_t tid = 0;
    double x = 0, z = 0, fromX = 0, fromZ = 0, distanceM = 0, expectedS = 0;
    bool available = false;
    std::int64_t startMs = 0, gatherMs = 0, endMs = 0;  // gatherMs: the gather approach began (0 = never)
    double movedM = 0;
    int hpLost = 0, hits = 0, ticks = 0, challenges = 0;
    std::string outcome, reason, evaded;  // evaded: why the engine left the Mine (route.evade)
  };

  void open(const nlohmann::json& decision);
  void close(const std::string& outcome, const std::string& reason);
  void hit(const game::HostState& host, int hp, int lost, const Monsters& monsters);

  static constexpr std::int64_t kAttackEveryMs = 3000;  // one record per burst of hits
  static constexpr double kNearM = 40;
  static constexpr std::size_t kMaxMonsters = 8;
  static constexpr double kJumpM = 60;  // farther in one tick: a teleport or a relog, not a flight

  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::optional<Visit> visit_;
  std::vector<Visit> done_;
  bool died_ = false;
  std::optional<platform::Vec3> last_;
  std::optional<int> lastHp_;
  DamageTicks ticks_;
  std::int64_t lastAttackMs_ = -1'000'000;
};

}  // namespace tcg::features
