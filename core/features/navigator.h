#pragma once
// Navigator (docs/design/phase-0.5-navigation.md): walks the character to a point anywhere in the
// world in short legs of a plan (movemap, else terrain), watches for no progress, falls, slides
// and unplanned swims, and climbs a recovery ladder before giving up:
//   1. mark the spot as a hazard and back off along the way it came   2. step aside 8 m, both sides
//   3. jump forward   4. step aside 16 and 25 m, both sides   5. Portal da Cidade (cooldown tracked)
//   6. Failed ("blocked")
// After each step that got somewhere it re-plans, along a known trail when one goes there. The same
// place for blockedMs, whatever the steps did: 5 and 6 at once (re/notes/walking.md).
// The caller then picks another goal or asks the Navigator advisor (applyAdvice).
// Far goals go through teleporters (game::TeleportNetwork): walk to the teleporter, npcHello,
// transmit, wait for the jump, then on to the next hop or the goal. A transmit that does not
// happen is not tried again on that trip: the rest is walked.
#include "features/executor.h"
#include "features/flight.h"
#include "features/flight_shape.h"
#include "features/rider.h"
#include "features/teleport_trip.h"
#include "features/walk_memory.h"
#include "game/movemap.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tcg::features {

struct NavLeg {
  float x = 0, z = 0;
  bool swim = false;
};

struct NavConfig {
  // Plan from a to b around the hazards; empty = unknown ground (walk straight); nullopt = still
  // searching: the character stands and the next tick asks again.
  std::function<std::optional<std::vector<NavLeg>>(float ax, float az, float bx, float bz,
                                                   const std::vector<game::Hazard>& avoid)>
      plan;
  double searchDriftM = 20;  // moved this far while the plan was searched: search again from here
  double arriveM = 3;
  double legReachM = 4;
  std::int64_t moveReissueMs = 3000;
  std::int64_t progressMs = 4000;  // no progressM closer to the leg end this long: stuck
  std::int64_t stepMs = 2500;      // the same within a recovery step
  double progressM = 2;
  double movingM = 4;           // moved this far in the window without closing in: a detour, not a wall
  std::int64_t slideMs = 4000;  // sliding this long without getting closer: stuck (short slides are normal)
  int maxDetours = 6;           // per leg
  double sameTurnM = 8;         // not closing in again this near to where it was so before: to and fro, a wall
  double fallDy = 5;            // dropped this much between ticks: fell off something
  float hazardR = 5;            // a learned obstacle
  float hazardAhead = 4;        // its centre ahead of the stuck character
  double stepAsideM = 8, backOffM = 8;
  double samePlaceM = 30;           // stuck again this near: still the same place
  std::int64_t blockedMs = 34'000;  // stuck at the same place this long: give up
  int maxRecoveries = 30;           // of one trip
  bool allowRecall = true;
  int recallSkill = 167;
  std::int64_t recallHoldMs = 15'000;
  std::int64_t recallCooldownMs = 30 * 60'000;  // assumed after a cast that did not teleport
  double recallJumpM = 20;                      // moved this far: the recall worked
  int maxAdvicePerTrip = 3;
  TeleportTripConfig teleport;
  // Flight: when no good teleport route exists and the goal is at least flyMinWalkM away.
  bool allowFly = false;
  double flyMinWalkM = 1200;
  FlightConfig flight;
  // Changes a flight before the takeoff: over the buildings on the way, landing beside a roof
  // (flight_shape.h). Set by the Daemon; empty = as asked.
  std::function<void(FlightPlan& plan, const platform::Vec3& from)> shapeFlight;
  // Where to go before the takeoff when it cannot be from here (in the water, under a roof).
  std::function<std::optional<LaunchSpot>(const platform::Vec3& from, const platform::Vec3& goal, bool swimming)> launchSpot;
  std::int64_t launchTimeoutMs = 90'000;  // not there by then: try the takeoff from where it is
  std::int64_t adviceTimeoutMs = 90'000;
  // The mount, for ground trips of its config().minM and more; null: on foot. Not owned.
  Rider* rider = nullptr;
  // Is the goal at this height reached from the ground there? Empty = yes.
  std::function<bool(const platform::Vec3& goal)> groundGoal;
  std::int64_t rideSearchMs = 12'000;  // no ground route found by then: fly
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

  // forceFly: fly whatever the distance. arriveM (> 0): end the cruise this close to the goal before
  // landing (an air hop onto an NPC's deck lands on it, not beside it); default FlightConfig::arriveM.
  // cruiseY (> 0): fly at this absolute height instead of altitudeM above the takeoff (an NPC
  // under a roof is reached level with its floor, not dropped onto the roof).
  // hoverMs (> 0): on arrival in the air, hold position this long before landing (a Route
  // evade: wait up there until the monster gives up). landAtEnd false: arrive in the air and stay
  // flying (a Route that never lands: it gathers from the air). A takeoff while already flying
  // just climbs.
  void go(float x, float z, const std::string& purpose, const platform::Vec3& from, bool forceFly = false, double arriveM = 0,
          double cruiseY = 0, std::int64_t hoverMs = 0, bool landAtEnd = true);
  // Right after go(): climb along this ramp (FlightPlan::ramp).
  void setRamp(std::optional<platform::Vec3> ramp) { flightPlan_.ramp = ramp; }
  void keepClear(double m) { flightPlan_.clearM = m; }  // right after go() (FlightPlan::clearM)
  void noAdvice() { adviceOff_ = true; }                // right after go(): a failure is final at once
  void walkOnly() { flyDisabled_ = true; }              // right after go(): no flight on this trip
  // Right after go() with forceFly: the mount may take the trip instead when it is faster by ground; goalY:
  // the height of the goal, when known. A flight that hovers or stays up is never replaced.
  void rideIfFaster(std::optional<float> goalY = std::nullopt) { mayRide_ = true, rideGoalY_ = goalY; }
  bool afoot();                   // off the mount; false: getting off, ask again next tick
  void cancel(bool land = true);  // land false: stop where it is, still flying
  Status tick(const NavView& v);
  Status status() const { return status_; }
  const std::string& purpose() const { return purpose_; }
  bool active() const { return status_ == Status::Moving; }
  // In the air on a flight of ours (takeoff to landing): callers let it land instead of cancelling.
  bool flying() const { return flight_.active(); }
  const platform::Vec3& destination() const { return dest_; }

  // Off: no teleporters and no Portal da Cidade, whatever they would save (the user asks for them).
  void allowTeleports(bool allowed) { teleport_.allow(allowed); }
  // A jump of the character may be ours: a teleport, a recall, a flight.
  bool jumping() const { return teleport_.active() || recallFrom_ || flight_.active(); }
  // The walk ordered last and the one before (the Client may still be on it); empty before the first.
  const std::vector<platform::Vec3>& orders() const { return orders_; }
  int recoveries() const { return recoveries_; }  // stuck signals of this trip

  // Learned hazards (shared per map; the Daemon persists them).
  const std::vector<game::Hazard>& hazards() const { return hazards_; }
  void addHazard(const game::Hazard& h, const std::string& reason);
  void learnAhead(const game::Hazard& h);
  void setHazards(std::vector<game::Hazard> h) { hazards_ = std::move(h); }
  bool takeHazardsChanged();
  // Ways walked without a stuck (shared the same way).
  const TrailBook& trails() const { return trails_; }
  void setTrails(TrailBook t) { trails_ = std::move(t); }
  bool takeTrailsChanged() { return std::exchange(trailsChanged_, false); }
  const std::string& failure() const { return failure_; }  // after Failed: blocked, teleport_failed, no_advice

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
  bool wantsNpcs() const { return teleport_.wantsNpcs(); }
  void setTeleportContext(TeleportContext ctx) { teleport_.setContext(std::move(ctx)); }

 private:
  void replan(const platform::Vec3& from);
  void search();  // asks for the plan from searchFrom_
  void issue(float x, float z, std::int64_t now);
  void recover(const NavView& v, const std::string& signal);
  bool samePlaceTooLong(const platform::Vec3& p);
  std::string recoveryStep(const NavView& v);  // takes the step step_; "": not possible here
  void stepTo(const platform::Vec3& p, float dx, float dz, double m);
  void remember(const NavView& v);  // where it walks: the way back, the trail, circles that were too big
  bool followTrail(const platform::Vec3& from);
  void fail(const std::string& reason, const platform::Vec3& at);
  double legDist(const platform::Vec3& p) const;
  bool teleportTick(const NavView& v);  // true: the tick is handled
  void walkToHop(const platform::Vec3& from);
  void walkToGoal(const platform::Vec3& from);  // teleports over (or none): the rest by ground
  bool launching(const NavView& v);             // true: still on the way to where it can take off
  void startFlight(const platform::Vec3& from);
  void flightTick(const NavView& v);
  bool choosingRide(const NavView& v);                // true: still looking for the ground route to compare
  void flyInstead();                                  // the ride is not working out
  double groundAhead(const platform::Vec3& p) const;  // metres of the plan left before the goal or a swim
  bool inSaddle(const NavView& v);                    // true: getting on or off, nothing else this tick
  bool holding(const NavView& v);                     // true: standing still (a recall casting, an advised wait)
  std::string stuckSignal(const NavView& v, bool plannedSwim);
  void walk(const NavView& v);
  bool watchProgress(const NavView& v);  // false: the recovery took over the tick
  void arrived(int recoveries);

  NavConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Status status_ = Status::Idle;
  std::vector<platform::Vec3> orders_;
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
  std::vector<platform::Vec3> replannedAt_;  // where it walked without closing in, on this trip
  platform::Vec3 windowStart_{};
  std::int64_t windowMs_ = -1;
  double windowFarM_ = 0;  // farthest from windowStart_ in the window
  std::optional<platform::Vec3> recallFrom_;
  std::vector<std::string> attempts_;
  std::string signal_;
  std::optional<NavLeg> detour_;  // step aside / back / advice target before resuming the plan
  std::vector<game::Hazard> hazards_;
  bool hazardsChanged_ = false;
  TrailBook trails_;
  bool trailsChanged_ = false, trailTried_ = false;  // tried: once a trip
  Trail walked_;                                     // since the start or the last stuck
  std::vector<platform::Vec3> recent_;               // the last metres, oldest first
  std::optional<platform::Vec3> stuckAt_;
  std::int64_t stuckMs_ = 0;
  float aheadX_ = 0, aheadZ_ = 0;  // unit vector to where it was going when it got stuck
  std::string failure_;
  bool adviceOff_ = false;
  bool advisor_ = false, adviceWanted_ = false;
  int advices_ = 0;
  std::int64_t adviceAskedMs_ = 0;
  platform::Vec3 goal_{};  // the trip's real destination while dest_ is a teleporter
  TeleportTrip teleport_;
  FlightController flight_;
  FlightPlan flightPlan_;  // what go() asked for, used if the trip flies
  bool travelDecided_ = false, flyDisabled_ = false, forceFly_ = false;
  std::optional<LaunchSpot> launch_;  // on the way there
  std::int64_t launchMs_ = 0;
  bool launchAsked_ = false;  // once a trip
  bool searching_ = false;    // the plan is not there yet
  platform::Vec3 searchFrom_{};
  bool mayRide_ = false;
  std::optional<float> rideGoalY_;
  enum class Ride { Undecided, Chosen, No } ride_ = Ride::Undecided;  // instead of a flight
  std::int64_t rideAskedMs_ = -1;
  bool planKnown_ = false;  // the plan is a route, not a straight guess
  bool planDue_ = false;    // no ground plan yet: the trip is to be flown or teleported
};

}  // namespace tcg::features
