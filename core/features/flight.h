#pragma once
// One flight of the Navigator (re/notes/flight.md): take off, climb to the cruise height, fly
// straight to the goal, land (or stay up). Failures end the flight with the character landing;
// the Navigator then goes on by ground.
#include "features/executor.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <string>

namespace tcg::features {

struct NavView {
  platform::Vec3 position;
  std::optional<game::Motion> motion;
};

struct FlightConfig {
  double altitudeM = 64;  // cruise this far above the takeoff ground
  double climbTolM = 1.0;
  int cruiseClimbs = 3;      // blocked in the cruise: climb this many times before failing
  double cruiseClimbM = 30;  // each such climb
  double arriveM = 8;
  std::int64_t takeoffWaitMs = 1800;  // takeoff animation / CECHPWorkFly before up input
  std::int64_t takeoffTimeoutMs = 5000;
  // Fallback without a shore in reach (NavConfig::launchSpot): the Client refuses takeoff in water (0x50c880): swim
  // up and retry the takeoff this often, for at most surfaceTimeoutMs.
  std::int64_t takeoffRetryMs = 1500;
  std::int64_t surfaceTimeoutMs = 20000;
  std::int64_t climbTimeoutMs = 30'000;
  std::int64_t climbStallMs = 6000;
  std::int64_t rampStallMs = 1500;  // no height gained on the ramp this long: straight up instead
  int climbClears = 2;              // a stalled climb (under a roof, a ledge): fly toward the goal, then climb again
  std::int64_t clearMs = 3000;
  int clearClimbs = 25;  // climbs of a flight with clearM
  std::int64_t clearStillMs = 5000;
  std::int64_t cruiseTimeoutMs = 240'000;
  std::int64_t progressMs = 20'000;
  double progressM = 5;
  std::int64_t reissueMs = 3000;
  std::int64_t landTimeoutMs = 45'000;
  double landTolM = 2.0;
  std::int64_t landStillMs = 3000;  // no longer falling this long, above the terrain: it stands on an island or a deck
};

struct FlightPlan {
  std::string purpose;
  platform::Vec3 goal;       // y: the height the moves carry
  double arriveM = 0;        // > 0: end the cruise this close to the goal; default FlightConfig::arriveM
  double cruiseY = 0;        // > 0: cruise at this absolute height
  std::int64_t hoverMs = 0;  // hold position this long in the air on arrival
  bool landAtEnd = true;     // false: arrive in the air and stay flying
  // Climb along this ramp instead of straight up; the caller knows the ground under it is clear. It
  // aims past cruiseY: the climb ends on the way, still at full speed.
  std::optional<platform::Vec3> ramp;
  // > 0: climb again whenever the ground comes this close below, or the flight stands still a moment
  // (live 2026-12-22, scripts/quest-run); 0: only when no progress is made for progressMs.
  double clearM = 0;
};

class FlightController {
 public:
  enum class Result { Flying, Arrived, Failed };

  FlightController(FlightConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  // Takeoff to landing.
  bool active() const { return state_ != State::None; }
  float cruiseY() const { return targetY_; }
  void start(FlightPlan plan, const platform::Vec3& from);
  Result tick(const NavView& v);
  // Stops the cruise; land: never leave the character hanging in the air.
  void cancel(bool land);
  // Forgets the flight without a command (a new trip takes over).
  void reset() { state_ = State::None; }

 private:
  enum class State { None, Takeoff, Climb, Descend, Clear, Cruise, Land };
  Result takeoff(const NavView& v, bool airborne);
  Result surface();
  Result climb(const platform::Vec3& p, bool airborne);
  Result descend(const platform::Vec3& p, bool airborne);
  Result clear(const platform::Vec3& p, bool airborne);
  Result cruise(const NavView& v, bool airborne);
  Result higher(const platform::Vec3& p, const char* why);
  Result arrive();
  Result land(const NavView& v, bool airborne);
  Result fail(const std::string& reason);
  void enter(State s);
  void enterClimb(const platform::Vec3& p);
  void climbStraight(const platform::Vec3& p);
  void enterCruise(const platform::Vec3& p);
  double goalDist(const platform::Vec3& p) const { return game::distance2d(p, plan_.goal); }

  FlightConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  FlightPlan plan_;
  State state_ = State::None;
  std::int64_t stateMs_ = 0, progressMs_ = 0, issueMs_ = 0, takeoffTryMs_ = 0, hoverStartMs_ = 0;
  float targetY_ = 0, best_ = 0, climbBest_ = 0;
  std::int64_t cruiseMs_ = 0, climbMs_ = 0;  // this cruise, this climb may take
  int climbClears_ = 0, cruiseClimbs_ = 0;
  bool surfacing_ = false;
  bool firstTick_ = false;
  bool onRamp_ = false;
};

}  // namespace tcg::features
