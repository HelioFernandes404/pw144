#include "features/flight.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
constexpr int kUp = 8, kDown = 9, kRelease = -1;  // ActionExecutor::holdInput
}  // namespace

void FlightController::enter(State s) {
  state_ = s;
  stateMs_ = clock_.monoMs();
}

void FlightController::enterClimb(const platform::Vec3& p) {
  enter(State::Climb);
  progressMs_ = stateMs_;
  climbBest_ = p.y;
  // Up at 5 m/s or more; climbStallMs catches a stall long before this.
  climbMs_ = std::max(c_.climbTimeoutMs, static_cast<std::int64_t>((targetY_ - p.y) * 400));
}

void FlightController::climbStraight(const platform::Vec3& p) {
  onRamp_ = false;
  exec_.holdInput(kUp);
  enterClimb(p);
}

void FlightController::enterCruise(const platform::Vec3& p) {
  enter(State::Cruise);
  best_ = static_cast<float>(goalDist(p));
  // Slow wings do about 5 m/s; progressMs catches a stall long before this.
  cruiseMs_ = std::max(c_.cruiseTimeoutMs, static_cast<std::int64_t>(goalDist(p) * 400));
  progressMs_ = stateMs_;
  issueMs_ = 0;
}

void FlightController::start(FlightPlan plan, const platform::Vec3& from) {
  plan_ = std::move(plan);
  if (plan_.arriveM <= 0) plan_.arriveM = c_.arriveM;
  enter(State::Takeoff);
  targetY_ = static_cast<float>(plan_.cruiseY > 0 ? plan_.cruiseY : from.y + c_.altitudeM);
  takeoffTryMs_ = stateMs_;
  hoverStartMs_ = 0;
  climbClears_ = cruiseClimbs_ = 0;
  surfacing_ = onRamp_ = false;
  firstTick_ = true;
  exec_.stop();
  // Refused when already flying (the Takeoff state then sees the air and climbs); a real refusal
  // ends in takeoff_timeout.
  exec_.takeoff();
  bus_.emit(ev::NavFlyStarted{plan_.purpose, plan_.goal.x, plan_.goal.z, targetY_});
}

void FlightController::cancel(bool land) {
  if (!active()) return;
  exec_.holdInput(kRelease);
  exec_.stop();
  if (land && state_ != State::Land) exec_.land();
  state_ = State::None;
}

FlightController::Result FlightController::fail(const std::string& reason) {
  exec_.holdInput(kRelease);
  if (state_ != State::Takeoff && state_ != State::Land) {
    exec_.stop();
    exec_.land();
  }
  state_ = State::None;
  bus_.emit(ev::NavFlyFailed{plan_.purpose, reason});
  return Result::Failed;
}

FlightController::Result FlightController::tick(const NavView& v) {
  const auto& p = v.position;
  bool airborne = v.motion && v.motion->env == 2;
  switch (state_) {
    case State::Takeoff: return takeoff(v, airborne);
    case State::Climb: return climb(p, airborne);
    case State::Descend: return descend(p, airborne);
    case State::Clear: return clear(p, airborne);
    case State::Cruise: return cruise(v, airborne);
    case State::Land: return land(v, airborne);
    case State::None: break;
  }
  return Result::Flying;
}

FlightController::Result FlightController::takeoff(const NavView& v, bool airborne) {
  const auto& p = v.position;
  auto waited = clock_.monoMs() - stateMs_;
  if (!airborne && v.motion && v.motion->env == 1) return surface();
  // Already in the air when the flight began (a Route that never lands): no takeoff to wait for.
  if (firstTick_ && airborne) stateMs_ -= c_.takeoffWaitMs;
  firstTick_ = false;
  if (clock_.monoMs() - stateMs_ < c_.takeoffWaitMs) return Result::Flying;
  if (!airborne)
    return waited > c_.takeoffTimeoutMs + (surfacing_ ? c_.surfaceTimeoutMs : 0) ? fail("takeoff_timeout") : Result::Flying;
  surfacing_ = false;
  if (p.y > targetY_ + static_cast<float>(c_.climbTolM)) {
    // Already above the cruise height (a Route that never lands, after a high leg): come down.
    exec_.holdInput(kDown);
    enter(State::Descend);
  } else if (plan_.ramp && exec_.flyTo(*plan_.ramp)) {
    onRamp_ = true;
    enterClimb(p);
  } else {
    climbStraight(p);
  }
  return Result::Flying;
}

// Submerged: the takeoff is refused until the surface. Swim up, retry the takeoff.
FlightController::Result FlightController::surface() {
  auto now = clock_.monoMs();
  if (!surfacing_) {
    surfacing_ = true;
    exec_.holdInput(kUp);
  }
  if (now - takeoffTryMs_ >= c_.takeoffRetryMs) {
    takeoffTryMs_ = now;
    exec_.takeoff();
  }
  return now - stateMs_ > c_.surfaceTimeoutMs ? fail("takeoff_in_water") : Result::Flying;
}

FlightController::Result FlightController::climb(const platform::Vec3& p, bool airborne) {
  auto now = clock_.monoMs();
  if (!airborne && now - stateMs_ > 1000) return fail("fell_during_climb");
  if (p.y >= targetY_ - static_cast<float>(c_.climbTolM)) {
    if (!onRamp_) exec_.holdInput(kRelease);
    onRamp_ = false;
    enterCruise(p);
    return Result::Flying;
  }
  if (p.y > climbBest_ + 0.5F) {
    climbBest_ = p.y;
    progressMs_ = now;
  } else if (onRamp_ && now - progressMs_ > c_.rampStallMs) {
    exec_.stop();  // something in the way, or the order was refused: up from here
    climbStraight(p);
    return Result::Flying;
  } else if (now - progressMs_ > c_.climbStallMs) {
    if (climbClears_ >= c_.climbClears) return fail("climb_stalled");
    // Something above (a roof, a ledge): fly toward the goal for a moment, then climb again.
    ++climbClears_;
    exec_.holdInput(kRelease);
    exec_.moveTo(plan_.goal);
    enter(State::Clear);
    bus_.emit(ev::NavStuck{plan_.purpose, "fly_clear", "climb_stalled", p.x, p.z});
    return Result::Flying;
  }
  return now - stateMs_ > climbMs_ ? fail("climb_timeout") : Result::Flying;
}

FlightController::Result FlightController::descend(const platform::Vec3& p, bool airborne) {
  bool down = p.y <= targetY_ + static_cast<float>(c_.climbTolM);
  if (!down && airborne && clock_.monoMs() - stateMs_ <= c_.climbTimeoutMs) return Result::Flying;
  exec_.holdInput(kRelease);
  if (!airborne) return fail("landed_early");
  enterCruise(p);
  return Result::Flying;
}

FlightController::Result FlightController::clear(const platform::Vec3& p, bool airborne) {
  if (!airborne) return fail("fell_during_climb");
  if (clock_.monoMs() - stateMs_ < c_.clearMs) return Result::Flying;
  exec_.stop();
  exec_.holdInput(kUp);
  enterClimb(p);
  return Result::Flying;
}

// Something ahead rises to the cruise height (a hill, 2026-12-21): climb and go on.
FlightController::Result FlightController::higher(const platform::Vec3& p, const char* why) {
  if (cruiseClimbs_ >= (plan_.clearM > 0 ? c_.clearClimbs : c_.cruiseClimbs)) return fail("no_progress");
  ++cruiseClimbs_;
  targetY_ = p.y + static_cast<float>(c_.cruiseClimbM);
  exec_.stop();
  exec_.holdInput(kUp);
  enterClimb(p);
  bus_.emit(ev::NavStuck{plan_.purpose, "fly_higher", why, p.x, p.z});
  return Result::Flying;
}

FlightController::Result FlightController::cruise(const NavView& v, bool airborne) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  if (!airborne) return fail("landed_early");
  double d = goalDist(p);
  if (d <= plan_.arriveM) return arrive();
  if (now - stateMs_ > cruiseMs_) return fail("cruise_timeout");
  if (d < best_ - c_.progressM) {
    best_ = static_cast<float>(d);
    progressMs_ = now;
  } else if (now - progressMs_ > (plan_.clearM > 0 ? c_.clearStillMs : c_.progressMs)) {
    return higher(p, "no_progress");
  }
  if (plan_.clearM > 0 && v.motion && p.y - v.motion->groundHeight < plan_.clearM) return higher(p, "low");
  if (now - issueMs_ >= c_.reissueMs) {
    exec_.moveTo(plan_.goal);
    issueMs_ = now;
  }
  return Result::Flying;
}

// Over the goal: hover when asked, then land or stay up.
FlightController::Result FlightController::arrive() {
  auto now = clock_.monoMs();
  if (plan_.hoverMs > 0) {
    if (!hoverStartMs_) {
      hoverStartMs_ = now;
      exec_.stop();
    }
    if (now - hoverStartMs_ < plan_.hoverMs) return Result::Flying;
  }
  exec_.stop();  // CECHPWorkFall would otherwise fight the cruise work
  if (!plan_.landAtEnd) {
    state_ = State::None;
    return Result::Arrived;
  }
  exec_.land();
  issueMs_ = 0;
  enter(State::Land);
  return Result::Flying;
}

FlightController::Result FlightController::land(const NavView& v, bool airborne) {
  // land clears the flying bit and starts CECHPWorkFall immediately (env becomes 0 at once),
  // so wait until the character is actually back at ground height.
  // The ground height is the terrain's: on an island in the sky it never matches, and after the time limit
  // the recovery took the character off it, into the water (map 468,568, 2026-12-24).
  if (issueMs_ == 0 || std::abs(v.position.y - best_) > 0.5F) {
    best_ = v.position.y;
    issueMs_ = clock_.monoMs();
  }
  bool still = v.motion && !airborne && clock_.monoMs() - issueMs_ >= c_.landStillMs;
  bool down = still || (v.motion && !airborne && v.position.y <= v.motion->groundHeight + static_cast<float>(c_.landTolM));
  if (down) {
    state_ = State::None;
    return Result::Arrived;
  }
  return clock_.monoMs() - stateMs_ > c_.landTimeoutMs ? fail("land_timeout") : Result::Flying;
}

}  // namespace tcg::features
