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
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {}

void Navigator::go(float x, float z, const std::string& purpose, const platform::Vec3& from, bool forceFly, double arriveM,
                   double cruiseY, std::int64_t hoverMs, bool landAtEnd) {
  cruiseY_ = cruiseY;
  hoverMs_ = hoverMs;
  landAtEnd_ = landAtEnd;
  hoverStartMs_ = 0;
  purpose_ = purpose;
  forceFly_ = forceFly;
  arriveM_ = arriveM > 0 ? arriveM : c_.flyArriveM;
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
  routeChecked_ = false;
  route_.clear();
  hop_ = 0;
  tstate_ = TState::None;
  flyState_ = FlyState::None;
  flyDisabled_ = false;
  travelDecided_ = false;
  blocked_.clear();
  replan(from);
  bus_.emit(ev::NavStarted{purpose_, x, z, static_cast<int>(legs_.size()), legs_.size() > 1 ? "plan" : "straight"});
}

void Navigator::cancel(bool land) {
  if (flyState_ != FlyState::None) {
    // Never leave the character hanging in the air unless asked (a Route that stays up): stop the
    // cruise and land.
    exec_.holdInput(-1);
    exec_.stop();
    if (land && flyState_ != FlyState::Land) exec_.land();
  }
  status_ = Status::Idle;
  tstate_ = TState::None;
  flyState_ = FlyState::None;
  route_.clear();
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

bool Navigator::wantsTeleportContext() const {
  return c_.teleports && status_ == Status::Moving && (!routeChecked_ || tstate_ != TState::None);
}

void Navigator::startHop(const platform::Vec3& from) {
  const auto& h = route_[hop_];
  dest_ = {h.x, from.y, h.z};
  tstate_ = TState::Walk;
  tstateMs_ = 0;
  tries_ = 0;
  step_ = recoveries_ = detours_ = 0;
  replan(from);
}

void Navigator::endTeleport(const platform::Vec3& from) {
  tstate_ = TState::None;
  route_.clear();
  dest_ = {goal_.x, from.y, goal_.z};
  step_ = 0;
  lastGood_ = from;
  haveY_ = false;
  replan(from);
}

void Navigator::teleportFailed(const std::string& reason, const platform::Vec3& from) {
  const auto& h = route_[hop_];
  blocked_.insert({h.tid, h.waypoint});
  bus_.emit(ev::NavTeleportFailed{static_cast<int>(h.tid), static_cast<int>(h.waypoint), reason});
  if (d2(from, goal_.x, goal_.z) >= c_.teleportMinWalkM) {
    tstate_ = TState::None;
    route_.clear();
    dest_ = {goal_.x, from.y, goal_.z};
    return fail("teleport_failed", from);  // a long walk is not the fallback: stop and say so
  }
  endTeleport(from);  // short enough: walk the rest; routeChecked_ stays set
}

bool Navigator::teleportTick(const NavView& v) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  if (!routeChecked_) {
    if (!c_.teleports) {
      routeChecked_ = true;
    } else if (tctx_.valid) {
      routeChecked_ = true;
      double walk = d2(p, goal_.x, goal_.z);
      if (walk >= c_.teleportMinWalkM) {
        auto lim = tctx_.limits;
        lim.blocked.insert(blocked_.begin(), blocked_.end());
        auto r = c_.teleports->plan(p.x, p.z, goal_.x, goal_.z, lim, c_.teleportPlan);
        if (r && r->walkM - r->costM >= c_.teleportMinSaveM) {
          route_ = r->hops;
          hop_ = 0;
          bus_.emit(ev::NavTeleportPlanned{purpose_, static_cast<int>(route_.size()), r->fee, r->walkM, r->costM});
          startHop(p);
        }
      }
    }
  }
  if (tstate_ == TState::None) return false;
  const auto& h = route_[hop_];
  if (tstate_ == TState::Walk) {
    if (d2(p, h.x, h.z) > c_.teleportReachM) return false;  // still walking: the normal tick
    exec_.stop();
    tstate_ = TState::Settle;  // the server ignores a hello from a character still moving
    tstateMs_ = now;
    return true;
  }
  if (tstate_ == TState::Settle) {
    if (now - tstateMs_ < c_.settleMs) return true;
    const game::ServiceNpc* npc = nullptr;
    for (const auto& n : tctx_.npcs)
      if (n.tid == h.tid && d2(p, n.position.x, n.position.z) < 30) npc = &n;
    if (!npc) {
      if (now - tstateMs_ > c_.teleportNpcWaitMs + c_.settleMs) teleportFailed("npc_not_found", p);
      return true;
    }
    if (!exec_.npcHello(npc->id)) {
      teleportFailed("hello_refused", p);
      return true;
    }
    tstate_ = TState::Hello;
    tstateMs_ = now;
    return true;
  }
  if (tstate_ == TState::Hello) {
    if (now - tstateMs_ < c_.helloHoldMs) return true;
    if (!exec_.transmit(h.index)) {
      teleportFailed("transmit_refused", p);
      return true;
    }
    tstate_ = TState::Wait;
    tstateMs_ = now;
    tfrom_ = p;
    ++tries_;
    return true;
  }
  // Wait for the jump
  if (d2(p, tfrom_.x, tfrom_.z) > c_.recallJumpM) {
    bus_.emit(ev::NavTeleported{static_cast<int>(h.tid), static_cast<int>(h.waypoint), p.x, p.z});
    if (++hop_ < route_.size()) {
      lastGood_ = p;
      haveY_ = false;
      startHop(p);
    } else {
      endTeleport(p);
    }
    return true;
  }
  if (now - tstateMs_ > c_.teleportJumpWaitMs) {
    if (tries_ < c_.transmitAttempts) {
      tstate_ = TState::Settle;  // greet again and send it once more
      tstateMs_ = now;
    } else {
      teleportFailed("no_jump", p);
    }
  }
  return true;
}

void Navigator::startFlight(const platform::Vec3& from) {
  auto now = clock_.monoMs();
  flyState_ = FlyState::Takeoff;
  flyStateMs_ = now;
  flyBaseY_ = from.y;
  flyTargetY_ = cruiseY_ > 0 ? static_cast<float>(cruiseY_) : from.y + static_cast<float>(c_.flyAltitudeM);
  flyBest_ = static_cast<float>(d2(from, goal_.x, goal_.z));
  flyProgressMs_ = now;
  flyIssueMs_ = 0;
  climbClears_ = 0;
  cruiseClimbs_ = 0;
  surfacing_ = false;
  takeoffTryMs_ = now;
  exec_.stop();
  // Refused when already flying (the Takeoff state then sees the air and climbs); a real refusal
  // ends in takeoff_timeout.
  exec_.takeoff();
  bus_.emit(ev::NavFlyStarted{purpose_, goal_.x, goal_.z, flyTargetY_});
}

void Navigator::flightFailed(const std::string& reason, const platform::Vec3& at) {
  auto now = clock_.monoMs();
  exec_.holdInput(-1);
  if (flyState_ == FlyState::Climb || flyState_ == FlyState::Descend || flyState_ == FlyState::Clear ||
      flyState_ == FlyState::Cruise) {
    exec_.stop();
    exec_.land();
  }
  flyState_ = FlyState::None;
  flyDisabled_ = true;
  bus_.emit(ev::NavFlyFailed{purpose_, reason});
  // Flight is an optimization: fall back to the normal ground plan from here.
  if (tstate_ == TState::None) {
    dest_ = {goal_.x, at.y, goal_.z};
    lastGood_ = at;
    haveY_ = false;
    step_ = recoveries_ = detours_ = 0;
    signal_.clear();
    replan(at);
    progressMs_ = now;
    lastMoveMs_ = 0;
  }
}

bool Navigator::flyTick(const NavView& v) {
  const auto& p = v.position;
  auto now = clock_.monoMs();
  bool airborne = v.motion && v.motion->env == 2;
  if (flyState_ == FlyState::Takeoff) {
    bool inWater = v.motion && v.motion->env == 1;
    if (!airborne && inWater) {
      // Submerged: the takeoff is refused until the surface. Swim up, retry the takeoff.
      if (!surfacing_) {
        surfacing_ = true;
        exec_.holdInput(8);
      }
      if (now - takeoffTryMs_ >= c_.flyTakeoffRetryMs) {
        takeoffTryMs_ = now;
        exec_.takeoff();
      }
      if (now - flyStateMs_ > c_.flySurfaceTimeoutMs) {
        exec_.holdInput(-1);
        surfacing_ = false;
        flightFailed("takeoff_in_water", p);
      }
      return true;
    }
    if (now - flyStateMs_ < c_.flyTakeoffWaitMs) return true;
    if (!airborne) {
      if (now - flyStateMs_ > c_.flyTakeoffTimeoutMs + (surfacing_ ? c_.flySurfaceTimeoutMs : 0))
        flightFailed("takeoff_timeout", p);
      return true;
    }
    surfacing_ = false;
    if (p.y > flyTargetY_ + static_cast<float>(c_.flyClimbTolM)) {
      // Already above the cruise height (a Route that never lands, after a high leg): come down.
      exec_.holdInput(9);
      flyState_ = FlyState::Descend;
      flyStateMs_ = now;
      return true;
    }
    exec_.holdInput(8);  // climb
    flyState_ = FlyState::Climb;
    flyStateMs_ = now;
    flyProgressMs_ = now;
    flyClimbBest_ = p.y;
    return true;
  }
  if (flyState_ == FlyState::Climb) {
    if (!airborne && now - flyStateMs_ > 1000) {
      flightFailed("fell_during_climb", p);
      return true;
    }
    if (p.y >= flyTargetY_ - static_cast<float>(c_.flyClimbTolM)) {
      exec_.holdInput(-1);
      flyState_ = FlyState::Cruise;
      flyStateMs_ = now;
      flyBest_ = static_cast<float>(d2(p, goal_.x, goal_.z));
      flyProgressMs_ = now;
      flyIssueMs_ = 0;
      return true;
    }
    if (p.y > flyClimbBest_ + 0.5F) {
      flyClimbBest_ = p.y;
      flyProgressMs_ = now;
    } else if (now - flyProgressMs_ > c_.flyClimbStallMs) {
      if (climbClears_ >= c_.flyClimbClears) {
        flightFailed("climb_stalled", p);
        return true;
      }
      // Something above (a roof, a ledge): fly toward the goal for a moment, then climb again.
      ++climbClears_;
      exec_.holdInput(-1);
      issue(goal_.x, goal_.z, now);
      flyState_ = FlyState::Clear;
      flyStateMs_ = now;
      bus_.emit(ev::NavStuck{purpose_, "fly_clear", "climb_stalled", p.x, p.z});
      return true;
    }
    if (now - flyStateMs_ > c_.flyClimbTimeoutMs) flightFailed("climb_timeout", p);
    return true;
  }
  if (flyState_ == FlyState::Descend) {
    bool down = p.y <= flyTargetY_ + static_cast<float>(c_.flyClimbTolM);
    if (down || !airborne || now - flyStateMs_ > c_.flyClimbTimeoutMs) {
      exec_.holdInput(-1);
      if (!airborne) {
        flightFailed("landed_early", p);
        return true;
      }
      flyState_ = FlyState::Cruise;
      flyStateMs_ = now;
      flyBest_ = static_cast<float>(d2(p, goal_.x, goal_.z));
      flyProgressMs_ = now;
      flyIssueMs_ = 0;
    }
    return true;
  }
  if (flyState_ == FlyState::Clear) {
    if (!airborne) {
      flightFailed("fell_during_climb", p);
      return true;
    }
    if (now - flyStateMs_ < c_.flyClearMs) return true;
    exec_.stop();
    exec_.holdInput(8);
    flyState_ = FlyState::Climb;
    flyStateMs_ = now;
    flyProgressMs_ = now;
    flyClimbBest_ = p.y;
    return true;
  }
  if (flyState_ == FlyState::Cruise) {
    if (!airborne) {
      flightFailed("landed_early", p);
      return true;
    }
    if (d2(p, goal_.x, goal_.z) <= arriveM_) {
      if (hoverMs_ > 0) {
        if (!hoverStartMs_) {
          hoverStartMs_ = now;
          exec_.stop();
        }
        if (now - hoverStartMs_ < hoverMs_) return true;
      }
      exec_.stop();       // CECHPWorkFall would otherwise fight the cruise work
      if (!landAtEnd_) {  // stay up: the caller goes on from the air
        status_ = Status::Arrived;
        bus_.emit(ev::NavArrived{purpose_, static_cast<int>(now - startMs_), recoveries_ + 1});
        flyState_ = FlyState::None;
        return true;
      }
      exec_.land();
      flyState_ = FlyState::Land;
      flyStateMs_ = now;
      return true;
    }
    if (now - flyStateMs_ > c_.flyCruiseTimeoutMs) {
      flightFailed("cruise_timeout", p);
      return true;
    }
    double d = d2(p, goal_.x, goal_.z);
    if (d < flyBest_ - c_.flyProgressM) {
      flyBest_ = static_cast<float>(d);
      flyProgressMs_ = now;
    } else if (now - flyProgressMs_ > c_.flyProgressMs) {
      // Blocked in the cruise: the ground ahead rises above the cruise height (a hill, 2026-12-21).
      // Climb higher and go on before giving up.
      if (cruiseClimbs_ < c_.flyCruiseClimbs) {
        ++cruiseClimbs_;
        flyTargetY_ = p.y + static_cast<float>(c_.flyCruiseClimbM);
        exec_.stop();
        exec_.holdInput(8);
        flyState_ = FlyState::Climb;
        flyStateMs_ = now;
        flyProgressMs_ = now;
        flyClimbBest_ = p.y;
        bus_.emit(ev::NavStuck{purpose_, "fly_higher", "no_progress", p.x, p.z});
        return true;
      }
      flightFailed("no_progress", p);
      return true;
    }
    if (now - flyIssueMs_ >= c_.flyReissueMs) {
      issue(goal_.x, goal_.z, now);
      flyIssueMs_ = now;
    }
    return true;
  }
  if (flyState_ == FlyState::Land) {
    // land clears the flying bit and starts CECHPWorkFall immediately (env becomes 0 at once),
    // so wait until the character is actually back at ground height.
    bool down = v.motion && !airborne && (p.y <= v.motion->groundHeight + static_cast<float>(c_.flyLandTolM));
    if (down || now - flyStateMs_ > c_.flyLandTimeoutMs) {
      if (!down) {
        flightFailed("land_timeout", p);
        return true;
      }
      status_ = Status::Arrived;
      bus_.emit(ev::NavFlyLanded{purpose_, static_cast<int>(now - startMs_), flyTargetY_});
      bus_.emit(ev::NavArrived{purpose_, static_cast<int>(now - startMs_), recoveries_ + 1});
      flyState_ = FlyState::None;
      return true;
    }
    return true;
  }
  return false;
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

Navigator::Status Navigator::tick(const NavView& v) {
  auto now = clock_.monoMs();
  if (status_ == Status::Advising && now - adviceAskedMs_ > c_.adviceTimeoutMs) {
    status_ = Status::Failed;
    bus_.emit(ev::NavFailed{purpose_, "no_advice", v.position.x, v.position.z});
  }
  if (status_ != Status::Moving) return status_;
  const auto& p = v.position;
  if (holdUntilMs_) {
    if (now < holdUntilMs_) return status_;  // Portal da Cidade is casting: any move cancels it
    holdUntilMs_ = 0;
    if (recallFrom_) {
      bool moved = d2(p, recallFrom_->x, recallFrom_->z) > c_.recallJumpM;
      recallFrom_.reset();
      bus_.emit(ev::NavRecall{moved ? "teleported" : "still_here"});
      if (!moved) {
        recallReadyMs_ = now + c_.recallCooldownMs;
        recover(v, signal_);
        return status_;
      }
      recallReadyMs_ = now + c_.recallCooldownMs;
      step_ = 0;
      lastGood_ = p;
      haveY_ = false;
      replan(p);
      return status_;
    }
    replan(p);  // after an advised wait
  }
  if (teleportTick(v)) return status_;
  if (flyState_ != FlyState::None) {
    flyTick(v);
    return status_;
  }
  if (!travelDecided_ && routeChecked_ && tstate_ == TState::None) {
    travelDecided_ = true;
    if (c_.allowFly && !flyDisabled_ && (forceFly_ || d2(p, goal_.x, goal_.z) >= c_.flyMinWalkM)) {
      startFlight(p);
      if (flyState_ != FlyState::None) return status_;
    }
  }
  if (tstate_ == TState::None && d2(p, dest_.x, dest_.z) <= c_.arriveM) {
    status_ = Status::Arrived;
    bus_.emit(ev::NavArrived{purpose_, static_cast<int>(now - startMs_), recoveries_});
    return status_;
  }
  bool plannedSwim = detour_ ? detour_->swim : leg_ < legs_.size() && legs_[leg_].swim;
  if (leg_ > 0 && leg_ <= legs_.size() && legs_[leg_ - 1].swim) plannedSwim = true;
  bool fell = haveY_ && lastY_ - p.y > c_.fallDy && !plannedSwim;
  lastY_ = p.y;
  haveY_ = true;
  if (fell) {
    recover(v, "fell");
    return status_;
  }
  if (v.motion && v.motion->mode == 4 && now - progressMs_ > c_.slideMs) {
    recover(v, "slide");
    return status_;
  }
  if (v.motion && v.motion->env == 1 && !plannedSwim && signal_ != "swim") {
    recover(v, "swim");  // in the water off the plan: re-plan from here (swims to a beach)
    return status_;
  }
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
      if (status_ != Status::Moving || holdUntilMs_) return status_;
    }
  }
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    if (detour_)
      issue(detour_->x, detour_->z, now);
    else if (leg_ < legs_.size())
      issue(legs_[leg_].x, legs_[leg_].z, now);
    else
      issue(dest_.x, dest_.z, now);
  }
  return status_;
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
