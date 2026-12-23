#pragma once
// The teleporter part of a Navigator trip (game::TeleportNetwork): plans the hops once, then at
// each teleporter: stand still, npcHello, transmit, wait for the jump. The Navigator walks between
// them. A hop that fails is not tried again on that trip.
#include "features/executor.h"
#include "game/reader.h"
#include "game/teleports.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tcg::features {

// Used when the straight walk is at least minWalkM and the route saves at least minSaveM (walking
// metres, a transmit counted as plan.hopCostM).
struct TeleportTripConfig {
  const game::TeleportNetwork* network = nullptr;  // unset: no teleports
  game::TeleportPlanConfig plan;
  double minWalkM = 1500, minSaveM = 800;
  double reachM = 5;                // close enough to the teleporter to talk
  std::int64_t npcWaitMs = 10'000;  // at the teleporter, its NPC not loaded: give up the hop
  std::int64_t settleMs = 1000;     // stopped at the teleporter before npcHello
  std::int64_t helloHoldMs = 2500;  // between npcHello and transmit
  int transmitAttempts = 2;         // per hop, before giving it up
  std::int64_t jumpWaitMs = 15'000;
  double jumpM = 20;  // moved this far: the transmit worked
};

// Live facts a teleport needs; the Daemon refreshes them (Navigator::setTeleportContext) while
// wantsTeleportContext(). npcs only matter at a teleporter.
struct TeleportContext {
  bool valid = false;
  game::TeleportLimits limits;
  std::vector<game::ServiceNpc> npcs;
};

// The teleport route from a to b when it is worth it: far enough, and it saves enough walking.
std::optional<game::TeleportRoute> worthTeleport(const TeleportTripConfig& c, const game::TeleportLimits& limits,
                                                 const platform::Vec3& from, const platform::Vec3& goal);

class TeleportTrip {
 public:
  // Walking: between teleporters (or none). Busy: at one, the character stays put. Jumped: landed,
  // hop() is the next teleporter. Done: landed from the last hop. Failed: this hop is given up.
  enum class Result { Walking, Busy, Jumped, Done, Failed };

  TeleportTrip(TeleportTripConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  void reset();                                     // a new trip: plan again, nothing blocked
  void allow(bool allowed) { allowed_ = allowed; }  // off: no new hops are planned
  bool allowed() const { return allowed_; }
  void cancel();  // stop hopping; the plan is not made again
  bool active() const { return state_ != State::None; }
  bool planned() const { return checked_; }  // decided: hops, or none worth it
  bool wantsContext() const { return c_.network && (!checked_ || active()); }
  bool wantsNpcs() const { return state_ == State::Walk || state_ == State::Settle; }
  void setContext(TeleportContext ctx) { ctx_ = std::move(ctx); }
  double minWalkM() const { return c_.minWalkM; }

  // Once per trip, when the context is there. true: walk to hop() first.
  bool plan(const platform::Vec3& from, const platform::Vec3& goal, const std::string& purpose);
  const game::TeleportHop& hop() const { return route_[hop_]; }
  Result tick(const platform::Vec3& p);

 private:
  enum class State { None, Walk, Settle, Hello, Wait };
  void enter(State s);
  void startHop();
  Result greet(const platform::Vec3& p);
  Result awaitJump(const platform::Vec3& p);
  Result fail(const std::string& reason);

  TeleportTripConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  bool allowed_ = true;
  bool checked_ = false;
  std::vector<game::TeleportHop> route_;
  std::size_t hop_ = 0;
  State state_ = State::None;
  std::int64_t stateMs_ = 0;
  platform::Vec3 from_{};
  int tries_ = 0;  // transmits sent on this hop
  std::set<std::pair<std::uint32_t, std::uint32_t>> blocked_;
  TeleportContext ctx_;
};

}  // namespace tcg::features
