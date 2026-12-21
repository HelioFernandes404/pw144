#pragma once
// Navigator (docs/design/phase-0.5-navigation.md): walks the character to a point anywhere in the
// world in short legs of a plan (movemap, else terrain), watches for no progress, falls, slides
// and unplanned swims, and climbs a recovery ladder before giving up:
//   1. re-plan with the blocked spot as a hazard   2. step aside   3. jump forward
//   4. back to the last good waypoint   5. Portal da Cidade (cooldown tracked)   6. Failed
// The caller then picks another goal or asks the Navigator advisor (applyAdvice).
// Far goals go through teleporters (game::TeleportNetwork): walk to the teleporter, npcHello,
// transmit, wait for the jump, then on to the next hop or the goal. A transmit that does not
// happen is not tried again on that trip: the rest is walked.
#include "features/executor.h"
#include "game/movemap.h"
#include "game/reader.h"
#include "game/teleports.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tcg::features {

struct NavLeg {
  float x = 0, z = 0;
  bool swim = false;
};

struct NavConfig {
  // Plan from a to b around the hazards; empty = unknown ground (walk straight).
  std::function<std::vector<NavLeg>(float ax, float az, float bx, float bz, const std::vector<game::Hazard>& avoid)> plan;
  double arriveM = 3;
  double legReachM = 4;
  std::int64_t moveReissueMs = 3000;
  std::int64_t progressMs = 10'000;  // no progressM closer to the leg end this long: stuck
  double progressM = 2;
  double movingM = 6;           // moved this far in the window without closing in: a detour, not a wall
  std::int64_t slideMs = 4000;  // sliding this long without getting closer: stuck (short slides are normal)
  int maxDetours = 3;           // per leg
  double fallDy = 5;            // dropped this much between ticks: fell off something
  float hazardR = 5;            // a learned obstacle
  float hazardAhead = 4;        // its centre ahead of the stuck character
  std::int64_t stepAsideMs = 4000;
  double stepAsideM = 8;
  bool allowRecall = true;
  int recallSkill = 167;
  std::int64_t recallHoldMs = 15'000;
  std::int64_t recallCooldownMs = 30 * 60'000;  // assumed after a cast that did not teleport
  double recallJumpM = 20;                      // moved this far: the recall worked
  int maxAdvicePerTrip = 3;
  // Teleporters: used when the straight walk is at least teleportMinWalkM and the route saves
  // at least teleportMinSaveM (walking metres, a transmit counted as plan.hopCostM).
  const game::TeleportNetwork* teleports = nullptr;
  game::TeleportPlanConfig teleportPlan;
  double teleportMinWalkM = 1500, teleportMinSaveM = 800;
  double teleportReachM = 5;                // close enough to the teleporter to talk
  std::int64_t teleportNpcWaitMs = 10'000;  // at the teleporter, its NPC not loaded: give up the hop
  std::int64_t settleMs = 1000;             // stopped at the teleporter before npcHello
  std::int64_t helloHoldMs = 2500;          // between npcHello and transmit
  int transmitAttempts = 2;                 // per hop, before giving it up
  std::int64_t teleportJumpWaitMs = 15'000;
  // Flight: when no good teleport route exists and the goal is far, take off, climb to
  // flyAltitudeM above the takeoff ground, cruise, then land.
  bool allowFly = false;
  double flyMinWalkM = 1200;
  double flyAltitudeM = 64;
  double flyClimbTolM = 1.0;
  int flyCruiseClimbs = 3;      // blocked in the cruise: climb this many times before failing
  double flyCruiseClimbM = 30;  // each such climb
  double flyArriveM = 8;
  std::int64_t flyTakeoffWaitMs = 1800;  // takeoff animation / CECHPWorkFly before up input
  std::int64_t flyTakeoffTimeoutMs = 5000;
  // In water the Client refuses takeoff until the character is at the surface (0x50c880): swim
  // up and retry the takeoff this often, for at most flySurfaceTimeoutMs.
  std::int64_t flyTakeoffRetryMs = 1500;
  std::int64_t flySurfaceTimeoutMs = 20000;
  std::int64_t flyClimbTimeoutMs = 30'000;
  std::int64_t flyClimbStallMs = 6000;
  int flyClimbClears = 2;  // a stalled climb (under a roof, a ledge): fly toward the goal, then climb again
  std::int64_t flyClearMs = 3000;
  std::int64_t flyCruiseTimeoutMs = 240'000;
  std::int64_t flyProgressMs = 20'000;
  double flyProgressM = 5;
  std::int64_t flyReissueMs = 3000;
  std::int64_t flyLandTimeoutMs = 45'000;
  double flyLandTolM = 2.0;
  std::int64_t adviceTimeoutMs = 90'000;
};

struct NavView {
  platform::Vec3 position;
  std::optional<game::Motion> motion;
};

// Live facts a teleport needs; the Daemon refreshes them (setTeleportContext) while
// wantsTeleportContext(). npcs only matter at a teleporter.
struct TeleportContext {
  bool valid = false;
  game::TeleportLimits limits;
  std::vector<game::ServiceNpc> npcs;
};

// What the advisor sees (structured facts, never the screen) and may answer.
struct NavSituation {
  std::string purpose;
  platform::Vec3 position, destination;
  std::vector<std::string> attempts;  // recovery steps already taken this trip
  std::string signal;                 // last stuck signal: no_progress, fell, slide, swim
  bool recallReady = true;
  std::vector<game::Hazard> hazards;  // near the character
};
struct NavAdvice {
  std::string action;  // walk_to, swim_to, jump, recall, mark_hazard, wait, change_goal, give_up
  float x = 0, z = 0, r = 0;
  std::int64_t ms = 0;
};

class Navigator {
 public:
  // Advising: the ladder is exhausted and the advisor was asked (until advice or a timeout).
  enum class Status { Idle, Moving, Arrived, Advising, Failed };

  Navigator(NavConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  // forceFly: take off whatever the distance (a short hop over roofs and ledges, e.g. to an NPC).
  // forceFly: fly whatever the distance. arriveM (> 0): end the cruise this close to the goal before
  // landing (an air hop onto an NPC's deck lands on it, not beside it); default flyArriveM.
  // cruiseY (> 0): fly at this absolute height instead of flyAltitudeM above the takeoff (an NPC
  // under a roof is reached level with its floor, not dropped onto the roof).
  // hoverMs (> 0): on arrival in the air, hold position this long before landing (a Route
  // evade: wait up there until the monster gives up). landAtEnd false: arrive in the air and stay
  // flying (a Route that never lands: it gathers from the air). A takeoff while already flying
  // just climbs.
  void go(float x, float z, const std::string& purpose, const platform::Vec3& from, bool forceFly = false, double arriveM = 0,
          double cruiseY = 0, std::int64_t hoverMs = 0, bool landAtEnd = true);
  void cancel(bool land = true);  // land false: stop where it is, still flying
  Status tick(const NavView& v);
  Status status() const { return status_; }
  const std::string& purpose() const { return purpose_; }
  bool active() const { return status_ == Status::Moving; }
  // In the air on a flight of ours (takeoff to landing): callers let it land instead of cancelling.
  bool flying() const { return flyState_ != FlyState::None; }
  const platform::Vec3& destination() const { return dest_; }

  // Learned hazards (shared per map; the Daemon persists them).
  const std::vector<game::Hazard>& hazards() const { return hazards_; }
  void addHazard(const game::Hazard& h, const std::string& reason);
  void setHazards(std::vector<game::Hazard> h) { hazards_ = std::move(h); }
  bool takeHazardsChanged();

  // After Failed: the facts for the advisor, and its answer (validated here).
  NavSituation situation(const NavView& v) const;
  bool applyAdvice(const NavAdvice& a, const NavView& v, std::string& reason);
  bool recallReady() const { return clock_.monoMs() >= recallReadyMs_; }
  // The Daemon says whether the advisor is connected; a failed trip then waits for its answer.
  void setAdvisor(bool available) { advisor_ = available; }
  // True once per Advising episode: the Daemon sends situation() to the advisor.
  bool takeAdviceRequest();
  // Teleports: whether the next tick needs the live context, and whether it needs the NPCs.
  bool wantsTeleportContext() const;
  bool wantsNpcs() const { return tstate_ == TState::Walk || tstate_ == TState::Settle; }
  void setTeleportContext(TeleportContext ctx) { tctx_ = std::move(ctx); }

 private:
  void replan(const platform::Vec3& from);
  void issue(float x, float z, std::int64_t now);
  void recover(const NavView& v, const std::string& signal);
  void fail(const std::string& reason, const platform::Vec3& at);
  double legDist(const platform::Vec3& p) const;
  enum class TState { None, Walk, Settle, Hello, Wait };
  bool teleportTick(const NavView& v);  // true: the tick is handled
  void startHop(const platform::Vec3& from);
  void endTeleport(const platform::Vec3& from);
  void teleportFailed(const std::string& reason, const platform::Vec3& from);
  enum class FlyState { None, Takeoff, Climb, Descend, Clear, Cruise, Land };
  bool flyTick(const NavView& v);
  void startFlight(const platform::Vec3& from);
  void flightFailed(const std::string& reason, const platform::Vec3& at);

  NavConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Status status_ = Status::Idle;
  std::string purpose_;
  platform::Vec3 dest_{};
  std::vector<NavLeg> legs_;
  std::size_t leg_ = 0;
  std::optional<platform::Vec3> lastGood_;
  std::int64_t startMs_ = 0, lastMoveMs_ = 0, progressMs_ = 0, holdUntilMs_ = 0, recallReadyMs_ = 0;
  double best_ = 0;
  float lastY_ = 0;
  bool haveY_ = false;
  int step_ = 0, recoveries_ = 0, detours_ = 0;
  platform::Vec3 windowStart_{};
  std::int64_t windowMs_ = -1;
  std::optional<platform::Vec3> recallFrom_;
  std::vector<std::string> attempts_;
  std::string signal_;
  std::optional<NavLeg> detour_;  // step aside / back / advice target before resuming the plan
  std::vector<game::Hazard> hazards_;
  bool hazardsChanged_ = false;
  bool advisor_ = false, adviceWanted_ = false;
  int advices_ = 0;
  std::int64_t adviceAskedMs_ = 0;
  // Teleports
  platform::Vec3 goal_{};  // the trip's real destination while dest_ is a teleporter
  bool routeChecked_ = false;
  std::vector<game::TeleportHop> route_;
  std::size_t hop_ = 0;
  TState tstate_ = TState::None;
  std::int64_t tstateMs_ = 0;
  platform::Vec3 tfrom_{};
  // Flight
  FlyState flyState_ = FlyState::None;
  bool travelDecided_ = false, flyDisabled_ = false, forceFly_ = false;
  double arriveM_ = 0, cruiseY_ = 0;
  std::int64_t hoverMs_ = 0, hoverStartMs_ = 0;
  bool landAtEnd_ = true;
  std::int64_t takeoffTryMs_ = 0;
  bool surfacing_ = false;
  int climbClears_ = 0;
  int cruiseClimbs_ = 0;
  std::int64_t flyStateMs_ = 0, flyProgressMs_ = 0, flyIssueMs_ = 0;
  float flyBaseY_ = 0, flyTargetY_ = 0, flyBest_ = 0, flyClimbBest_ = 0;
  int tries_ = 0;  // transmits sent on this hop
  std::set<std::pair<std::uint32_t, std::uint32_t>> blocked_;
  TeleportContext tctx_;
};

}  // namespace tcg::features
