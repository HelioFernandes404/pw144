#pragma once
// mode = "gather": the Route (Gathering engine), flying between Mines when configured.
#include "apps/daemon/activity.h"
#include "features/gathering.h"
#include "features/navigator.h"
#include "features/route_telemetry.h"
#include "features/rush_flight.h"
#include "game/terrain.h"

#include <array>

namespace tcg::daemon {

class GatherActivity final : public Activity {
 public:
  explicit GatherActivity(const Services& s);
  const char* name() const override { return "gather"; }
  void tick(const World& world, const TickState& t) override;
  std::optional<nlohmann::json> handle(const Command& c, const World& world) override;
  void describe(nlohmann::json& status) const override;
  bool drivesCharacter() const override { return wanted_; }
  bool takeRelogRequest() override { return gathering_.takeRelogRequest(); }
  void shutdown() override { gathering_.stop(); }

 private:
  // The server's Mine list around the Route, asked for every map_refresh_ms (nullopt: stale).
  std::optional<std::vector<features::MapCandidate>> mapList(const World& world);

  void startMemory();
  void startMobBook();
  void rush(const World& world, bool blocked);  // accelerated flight on the long legs

  Services s_;
  game::Terrain terrain_;
  features::Navigator nav_;
  features::GatheringEngine gathering_;
  features::RouteTelemetry telemetry_;
  features::RushFlight rush_;
  features::RouteMemory memory_;  // learns only with route_memory = true
  bool wanted_;
  std::array<int, 4> mapRect_{0, 0, 0, 0};
  std::int64_t lastMapRequestMs_ = -1'000'000, lastMapSentOkMs_ = -1'000'000;
  std::optional<long> mapCount_;
  // Incident triggers (ADR 0007): repeated failures, no Gathering for a while.
  int failStreak_ = 0;
  bool wasDead_ = false;
  features::MobBook mobs_;  // runs/account-N/mob-book.json
  std::optional<game::RushFly> rushFly_;
  std::int64_t aroundMs_ = 0;  // last read of the other players and the monsters
  std::int64_t lastGatherMs_;
};

}  // namespace tcg::daemon
