#include "features/navigator.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
double d2(const platform::Vec3& a, float x, float z) { return std::hypot(a.x - x, a.z - z); }
}  // namespace

Navigator::Navigator(NavConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
    : c_(std::move(config)),
      exec_(executor),
      bus_(bus),
      clock_(clock),
      teleport_(c_.teleport, executor, bus, clock),
      flight_(c_.flight, executor, bus, clock) {}

void Navigator::go(float x, float z, const std::string& purpose, const platform::Vec3& from, bool forceFly, double arriveM,
                   double cruiseY, std::int64_t hoverMs, bool landAtEnd) {
  purpose_ = purpose;
  forceFly_ = forceFly;
  flightPlan_ = {purpose, {x, from.y, z}, arriveM, cruiseY, hoverMs, landAtEnd, std::nullopt};
  dest_ = {x, from.y, z};
  attempts_.clear();
  signal_.clear();
  step_ = recoveries_ = advices_ = detours_ = 0;
  holdUntilMs_ = 0;
  adviceWanted_ = false;
  recallFrom_.reset();
  lastGood_ = from;
  haveY_ = false;
  startMs_ = clock_.monoMs();
  status_ = Status::Moving;
  goal_ = dest_;
  teleport_.reset();
  flight_.reset();
  flyDisabled_ = false;
  travelDecided_ = false;
  replan(from);
  bus_.emit(ev::NavStarted{purpose_, x, z, static_cast<int>(legs_.size()), legs_.size() > 1 ? "plan" : "straight"});
}

void Navigator::cancel(bool land) {
  flight_.cancel(land);
  teleport_.cancel();
  status_ = Status::Idle;
  legs_.clear();
  detour_.reset();
}

void Navigator::replan(const platform::Vec3& from) {
  legs_ = c_.plan ? c_.plan(from.x, from.z, dest_.x, dest_.z, hazards_) : std::vector<NavLeg>{};
  if (legs_.empty() || std::hypot(legs_.back().x - dest_.x, legs_.back().z - dest_.z) > c_.arriveM)
    legs_.push_back({dest_.x, dest_.z, false});
  leg_ = 0;
  detour_.reset();
  lastMoveMs_ = 0;
  progressMs_ = clock_.monoMs();
  best_ = legDist(from);
}

double Navigator::legDist(const platform::Vec3& p) const {
  if (detour_) return d2(p, detour_->x, detour_->z);
  if (leg_ < legs_.size()) return d2(p, legs_[leg_].x, legs_[leg_].z);
  return d2(p, dest_.x, dest_.z);
}

void Navigator::issue(float x, float z, std::int64_t now) {
  exec_.moveTo({x, dest_.y, z});
  lastMoveMs_ = now;
}

void Navigator::addHazard(const game::Hazard& h, const std::string& reason) {
  for (const auto& o : hazards_)
    if (std::hypot(o.x - h.x, o.z - h.z) < std::max(o.r, h.r) * 0.5F) return;  // known already
  hazards_.push_back(h);
  hazardsChanged_ = true;
  bus_.emit(ev::NavHazardAdded{h.x, h.z, h.r, reason});
}

bool Navigator::takeHazardsChanged() {
  bool c = hazardsChanged_;
  hazardsChanged_ = false;
  return c;
}

void Navigator::fail(const std::string& reason, const platform::Vec3& at) {
  detour_.reset();
  if (advisor_ && advices_ < c_.maxAdvicePerTrip) {
    ++advices_;
    status_ = Status::Advising;
    adviceWanted_ = true;
    adviceAskedMs_ = clock_.monoMs();
    bus_.emit(ev::NavAdviceRequested{purpose_, at.x, at.z, static_cast<int>(attempts_.size())});
    return;
  }
  status_ = Status::Failed;
  bus_.emit(ev::NavFailed{purpose_, reason, at.x, at.z});
}

bool Navigator::wantsTeleportContext() const { return status_ == Status::Moving && teleport_.wantsContext(); }

void Navigator::walkToHop(const platform::Vec3& from) {
  dest_ = {teleport_.hop().x, from.y, teleport_.hop().z};
  step_ = recoveries_ = detours_ = 0;
  replan(from);
}

void Navigator::walkToGoal(const platform::Vec3& from) {
  dest_ = {goal_.x, from.y, goal_.z};
  step_ = 0;
  lastGood_ = from;
  haveY_ = false;
  replan(from);
}

bool Navigator::teleportTick(const NavView& v) {
  const auto& p = v.position;
  if (teleport_.plan(p, goal_, purpose_)) walkToHop(p);
  switch (teleport_.tick(p)) {
    case TeleportTrip::Result::Walking: return false;
    case TeleportTrip::Result::Busy: break;
    case TeleportTrip::Result::Jumped:
      lastGood_ = p;
      haveY_ = false;
      walkToHop(p);
      break;
    case TeleportTrip::Result::Done: walkToGoal(p); break;
    case TeleportTrip::Result::Failed:
      if (d2(p, goal_.x, goal_.z) >= teleport_.minWalkM()) {
        dest_ = {goal_.x, p.y, goal_.z};
        fail("teleport_failed", p);  // a long walk is not the fallback: stop and say so
      } else {
        walkToGoal(p);  // short enough: walk the rest; no second plan
      }
      break;
  }
  return true;
}

void Navigator::startFlight(const platform::Vec3& from) {
  flightPlan_.goal = {goal_.x, dest_.y, goal_.z};
  if (c_.shapeFlight && flightPlan_.cruiseY <= 0) c_.shapeFlight(flightPlan_, from);
  flight_.start(flightPlan_, from);
}

void Navigator::arrived(int recoveries) {
  status_ = Status::Arrived;
  bus_.emit(ev::NavArrived{purpose_, static_cast<int>(clock_.monoMs() - startMs_), recoveries});
}

void Navigator::flightTick(const NavView& v) {
  const auto& p = v.position;
  switch (flight_.tick(v)) {
    case FlightController::Result::Flying: return;
    case FlightController::Result::Arrived:
      if (flightPlan_.landAtEnd)
        bus_.emit(ev::NavFlyLanded{purpose_, static_cast<int>(clock_.monoMs() - startMs_), flight_.cruiseY()});
      // Landed beside a roof (shapeFlight): the last metres on foot.
      if (game::distance2d(flightPlan_.goal, goal_) > c_.arriveM) {
        flyDisabled_ = true;
        return walkToGoal(p);
      }
      return arrived(recoveries_ + 1);
    case FlightController::Result::Failed:
      flyDisabled_ = true;
      if (teleport_.active()) return;
      // Flight is an optimization: fall back to the normal ground plan from here.
      recoveries_ = detours_ = 0;
      signal_.clear();
      walkToGoal(p);
  }
}

bool Navigator::takeAdviceRequest() {
  bool w = adviceWanted_ && status_ == Status::Advising;
  adviceWanted_ = false;
  return w;
}

void Navigator::recover(const NavView& v, const std::string& signal) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  signal_ = signal;
  ++recoveries_;
  float tx = detour_ ? detour_->x : leg_ < legs_.size() ? legs_[leg_].x : dest_.x;
  float tz = detour_ ? detour_->z : leg_ < legs_.size() ? legs_[leg_].z : dest_.z;
  double len = std::max(1e-3, d2(p, tx, tz));
  auto dx = static_cast<float>((tx - p.x) / len), dz = static_cast<float>((tz - p.z) / len);
  for (;;) {
    ++step_;
    std::string name;
    if (step_ == 1) {
      name = "replan";
      if (signal == "no_progress") addHazard({p.x + dx * c_.hazardAhead, p.z + dz * c_.hazardAhead, c_.hazardR}, "blocked");
      replan(p);
    } else if (step_ == 2) {
      name = "step_aside";
      float side = recoveries_ % 2 ? 1.0F : -1.0F;
      detour_ =
          NavLeg{p.x - dz * static_cast<float>(c_.stepAsideM) * side, p.z + dx * static_cast<float>(c_.stepAsideM) * side, false};
      lastMoveMs_ = 0;
    } else if (step_ == 3) {
      if (v.motion && v.motion->mode == 4) continue;  // no jumping while sliding
      name = "jump";
      exec_.jump();
      lastMoveMs_ = 0;
    } else if (step_ == 4) {
      if (!lastGood_ || d2(p, lastGood_->x, lastGood_->z) < c_.legReachM) continue;
      name = "back";
      detour_ = NavLeg{lastGood_->x, lastGood_->z, false};
      lastMoveMs_ = 0;
    } else if (step_ == 5) {
      if (!c_.allowRecall || !recallReady()) continue;
      name = "recall";
      exec_.stop();
      exec_.castSkill(c_.recallSkill);
      holdUntilMs_ = now + c_.recallHoldMs;
      recallFrom_ = p;
    } else {
      attempts_.push_back("exhausted");
      return fail("exhausted", p);
    }
    attempts_.push_back(name);
    bus_.emit(ev::NavStuck{purpose_, name, signal, p.x, p.z});
    progressMs_ = now;
    best_ = legDist(p);
    return;
  }
}

bool Navigator::holding(const NavView& v) {
  if (!holdUntilMs_) return false;
  const auto& p = v.position;
  auto now = clock_.monoMs();
  if (now < holdUntilMs_) return true;  // Portal da Cidade is casting: any move cancels it
  holdUntilMs_ = 0;
  if (!recallFrom_) {
    replan(p);  // after an advised wait
    return false;
  }
  bool moved = d2(p, recallFrom_->x, recallFrom_->z) > c_.recallJumpM;
  recallFrom_.reset();
  recallReadyMs_ = now + c_.recallCooldownMs;
  bus_.emit(ev::NavRecall{moved ? "teleported" : "still_here"});
  if (!moved) {
    recover(v, signal_);
    return true;
  }
  step_ = 0;
  lastGood_ = p;
  haveY_ = false;
  replan(p);
  return true;
}

Navigator::Status Navigator::tick(const NavView& v) {
  const auto& p = v.position;
  if (status_ == Status::Advising && clock_.monoMs() - adviceAskedMs_ > c_.adviceTimeoutMs) {
    status_ = Status::Failed;
    bus_.emit(ev::NavFailed{purpose_, "no_advice", p.x, p.z});
  }
  if (status_ != Status::Moving || holding(v) || teleportTick(v)) return status_;
  if (flight_.active()) {
    flightTick(v);
    return status_;
  }
  if (!travelDecided_ && teleport_.planned() && !teleport_.active()) {
    travelDecided_ = true;
    if (c_.allowFly && !flyDisabled_ && (forceFly_ || d2(p, goal_.x, goal_.z) >= c_.flyMinWalkM)) {
      startFlight(p);
      return status_;
    }
  }
  if (!teleport_.active() && d2(p, dest_.x, dest_.z) <= c_.arriveM)
    arrived(recoveries_);
  else
    walk(v);
  return status_;
}

// Why the walk went wrong this tick ("": it did not): fell, slide, swim.
std::string Navigator::stuckSignal(const NavView& v, bool plannedSwim) {
  float y = v.position.y;
  bool fell = haveY_ && lastY_ - y > c_.fallDy && !plannedSwim;
  lastY_ = y;
  haveY_ = true;
  if (fell) return "fell";
  if (v.motion && v.motion->mode == 4 && clock_.monoMs() - progressMs_ > c_.slideMs) return "slide";
  // In the water off the plan: re-plan from here (swims to a beach).
  if (v.motion && v.motion->env == 1 && !plannedSwim && signal_ != "swim") return "swim";
  return "";
}

bool Navigator::watchProgress(const NavView& v) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  if (now - progressMs_ < 1 || windowMs_ != progressMs_) windowStart_ = p, windowMs_ = progressMs_;
  if (double d = legDist(p); d < best_ - c_.progressM) {
    best_ = d;
    progressMs_ = now;
  } else if (now - progressMs_ > c_.progressMs) {
    if (d2(p, windowStart_.x, windowStart_.z) > c_.movingM && detours_ < c_.maxDetours) {
      // Walking, just not closer to this leg (the Client paths around something): re-plan, no hazard.
      ++detours_;
      replan(p);
    } else {
      recover(v, "no_progress");
      return status_ == Status::Moving && !holdUntilMs_;
    }
  }
  return true;
}

void Navigator::walk(const NavView& v) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  bool plannedSwim = detour_ ? detour_->swim : leg_ < legs_.size() && legs_[leg_].swim;
  if (leg_ > 0 && leg_ <= legs_.size() && legs_[leg_ - 1].swim) plannedSwim = true;
  if (auto signal = stuckSignal(v, plannedSwim); !signal.empty()) return recover(v, signal);
  // Leg reached
  if (legDist(p) <= c_.legReachM) {
    if (detour_) {
      detour_.reset();
      if (step_ >= 2) replan(p);
    } else {
      lastGood_ = p;
      ++leg_;
      step_ = detours_ = 0;
      signal_.clear();
    }
    progressMs_ = now;
    best_ = legDist(p);
    lastMoveMs_ = 0;
  }
  if (!watchProgress(v)) return;
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    if (detour_)
      issue(detour_->x, detour_->z, now);
    else if (leg_ < legs_.size())
      issue(legs_[leg_].x, legs_[leg_].z, now);
    else
      issue(dest_.x, dest_.z, now);
  }
}

NavSituation Navigator::situation(const NavView& v) const {
  NavSituation s{purpose_, v.position, dest_, attempts_, signal_, recallReady(), {}};
  for (const auto& h : hazards_)
    if (d2(v.position, h.x, h.z) < 150) s.hazards.push_back(h);
  return s;
}

bool Navigator::applyAdvice(const NavAdvice& a, const NavView& v, std::string& reason) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  bool ok = true;
  reason.clear();
  if (status_ != Status::Advising && status_ != Status::Failed) {
    reason = "not stuck";
    return false;
  }
  auto inHazard = [&](float x, float z) {
    return std::any_of(hazards_.begin(), hazards_.end(),
                       [&](const game::Hazard& h) { return std::hypot(h.x - x, h.z - z) < h.r; });
  };
  if (a.action == "walk_to" || a.action == "swim_to") {
    if (d2(p, a.x, a.z) > 200)
      ok = false, reason = "farther than 200 m";
    else if (inHazard(a.x, a.z))
      ok = false, reason = "inside a hazard";
    else {
      detour_ = NavLeg{a.x, a.z, a.action == "swim_to"};
      step_ = 1;  // the ladder resumes after the advice
      status_ = Status::Moving;
      lastMoveMs_ = 0;
      progressMs_ = now;
      best_ = legDist(p);
    }
  } else if (a.action == "jump") {
    exec_.jump();
    status_ = Status::Moving;
    step_ = 1;
    progressMs_ = now;
  } else if (a.action == "fly") {
    if (!c_.allowFly)
      ok = false, reason = "flight disabled";
    else {
      detour_.reset();
      goal_ = dest_;
      travelDecided_ = true;
      status_ = Status::Moving;
      step_ = 0;
      startFlight(p);
    }
  } else if (a.action == "recall") {
    if (!recallReady())
      ok = false, reason = "on cooldown";
    else {
      exec_.stop();
      exec_.castSkill(c_.recallSkill);
      holdUntilMs_ = now + c_.recallHoldMs;
      recallFrom_ = p;
      status_ = Status::Moving;
    }
  } else if (a.action == "mark_hazard") {
    if (a.r <= 0 || a.r > 30 || d2(p, a.x, a.z) > 200)
      ok = false, reason = "radius 0..30 m within 200 m";
    else {
      addHazard({a.x, a.z, a.r}, "advisor");
      status_ = Status::Moving;
      step_ = 0;
      replan(p);
    }
  } else if (a.action == "wait") {
    holdUntilMs_ = now + std::clamp<std::int64_t>(a.ms, 1000, 60'000);
    status_ = Status::Moving;
  } else if (a.action == "change_goal" || a.action == "give_up") {
    status_ = Status::Failed;  // the caller acts on it
  } else {
    ok = false;
    reason = "unknown action";
  }
  bus_.emit(ev::NavAdviceApplied{a.action, a.x, a.z, ok, reason});
  return ok;
}

}  // namespace tcg::features
