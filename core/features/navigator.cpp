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
  adviceWanted_ = adviceOff_ = false;
  recallFrom_.reset();
  walked_.clear();
  recent_.clear();
  stuckAt_.reset();
  trailTried_ = false;
  failure_.clear();
  lastGood_ = from;
  haveY_ = false;
  startMs_ = clock_.monoMs();
  status_ = Status::Moving;
  orders_.clear();
  replannedAt_.clear();
  goal_ = dest_;
  teleport_.reset();
  flight_.reset();
  flyDisabled_ = false;
  launch_.reset();
  launchAsked_ = false;
  travelDecided_ = false;
  mayRide_ = false;
  rideGoalY_.reset();
  ride_ = Ride::Undecided;
  rideAskedMs_ = -1;
  // The ground plan of a long trip can take most of a minute: only when it is walked after all.
  planDue_ = c_.allowFly && (forceFly || d2(from, x, z) >= c_.flyMinWalkM);
  planDue_ ? legs_.clear() : replan(from);
  bus_.emit(ev::NavStarted{purpose_, x, z, static_cast<int>(legs_.size()),
                           planDue_ || searching_ ? "later"
                           : legs_.size() > 1     ? "plan"
                                                  : "straight"});
}

void Navigator::cancel(bool land) {
  flight_.cancel(land);
  teleport_.cancel();
  status_ = Status::Idle;
  searching_ = false;
  legs_.clear();
  detour_.reset();
}

void Navigator::replan(const platform::Vec3& from) {
  planDue_ = false;
  searchFrom_ = from;
  legs_.clear();
  leg_ = 0;
  detour_.reset();
  search();
}

void Navigator::search() {
  progressMs_ = clock_.monoMs();
  if (followTrail(searchFrom_)) {
    searching_ = false;
  } else {
    auto legs = c_.plan ? c_.plan(searchFrom_.x, searchFrom_.z, dest_.x, dest_.z, hazardsToAvoid(hazards_, dest_))
                        : std::vector<NavLeg>{};
    searching_ = !legs;
    if (!legs) return;
    legs_ = std::move(*legs);
  }
  constexpr double kGapM = 30;  // the route stops this far short: it does not get there
  planKnown_ = !legs_.empty() && std::hypot(legs_.back().x - dest_.x, legs_.back().z - dest_.z) <= kGapM;
  if (legs_.empty() || std::hypot(legs_.back().x - dest_.x, legs_.back().z - dest_.z) > c_.arriveM)
    legs_.push_back({dest_.x, dest_.z, false});
  lastMoveMs_ = 0;
  best_ = legDist(searchFrom_);
}

double Navigator::legDist(const platform::Vec3& p) const {
  if (detour_) return d2(p, detour_->x, detour_->z);
  if (leg_ < legs_.size()) return d2(p, legs_[leg_].x, legs_[leg_].z);
  return d2(p, dest_.x, dest_.z);
}

void Navigator::issue(float x, float z, std::int64_t now) {
  exec_.moveTo({x, dest_.y, z});
  orders_.push_back({x, dest_.y, z});
  if (orders_.size() > 2) orders_.erase(orders_.begin());
  lastMoveMs_ = now;
}

void Navigator::addHazard(const game::Hazard& h, const std::string& reason) {
  const auto* now = learnHazard(hazards_, h);
  if (!now) return;  // known already
  hazardsChanged_ = true;
  bus_.emit(ev::NavHazardAdded{now->x, now->z, now->r, reason});
}

// A pillar beside an NPC must be known, to be walked around, but one grew to 22 m over the NPC itself and every later trip
// failed or went 700 m the wrong way (2202 and 285,567, 2026-12-25): not learned any wider than leaves the goal free.
void Navigator::learnAhead(const game::Hazard& h) {
  constexpr double kRoomM = 2;
  auto trial = hazards_;
  const auto* grown = learnHazard(trial, h);
  auto covers = [&](double x, double z) { return std::hypot(grown->x - x, grown->z - z) < grown->r + kRoomM; };
  if (grown && (covers(goal_.x, goal_.z) || (teleport_.active() && covers(teleport_.hop().x, teleport_.hop().z)))) return;
  addHazard(h, "blocked");
}

bool Navigator::takeHazardsChanged() {
  bool c = hazardsChanged_;
  hazardsChanged_ = false;
  return c;
}

void Navigator::fail(const std::string& reason, const platform::Vec3& at) {
  detour_.reset();
  failure_ = reason;
  if (advisor_ && !adviceOff_ && advices_ < c_.maxAdvicePerTrip) {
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
  constexpr double kTalkM = 6;
  if (teleport_.active() && d2(p, teleport_.hop().x, teleport_.hop().z) <= kTalkM && !afoot()) return true;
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

double Navigator::groundAhead(const platform::Vec3& p) const {
  if (leg_ >= legs_.size()) return d2(p, dest_.x, dest_.z);
  double m = 0;
  float x = p.x, z = p.z;
  for (std::size_t i = leg_; i < legs_.size() && !legs_[i].swim; ++i) {
    m += std::hypot(legs_[i].x - x, legs_[i].z - z);
    x = legs_[i].x, z = legs_[i].z;
  }
  return m;
}

bool Navigator::inSaddle(const NavView& v) {
  auto* r = c_.rider;
  if (!r || !r->config().ride) return false;
  double ahead = detour_ ? 0 : groundAhead(v.position);
  bool wet = (v.motion && v.motion->env == 1) || (!detour_ && leg_ < legs_.size() && legs_[leg_].swim);
  bool busy = wet ? r->dismount() : ahead >= r->config().minM && r->mount(v.motion);
  if (ride_ == Ride::Chosen && !r->riding() && !busy && !r->available()) {
    flyInstead();
    return true;
  }
  if (!busy) return false;
  progressMs_ = clock_.monoMs();
  best_ = legDist(v.position);
  lastMoveMs_ = 0;
  return true;
}

bool Navigator::afoot() { return !c_.rider || !c_.rider->config().ride || !c_.rider->dismount(); }

void Navigator::flyInstead() {
  ride_ = Ride::No;
  travelDecided_ = false;
  forceFly_ = true;  // what the ride replaced
  dest_ = goal_;
  step_ = recoveries_ = detours_ = 0;
  detour_.reset();
  signal_.clear();
  searching_ = false;
}

// A trip about to fly: is it faster on the mount? Its ground route is looked for first.
bool Navigator::choosingRide(const NavView& v) {
  const auto& p = v.position;
  auto* r = c_.rider;
  auto now = clock_.monoMs();
  if (ride_ != Ride::Undecided) return false;
  bool replaceable = (!forceFly_ || mayRide_) && flightPlan_.landAtEnd && !flightPlan_.hoverMs && !launch_;
  bool dry = v.motion && v.motion->env == 0;
  if (!r || !r->available() || !replaceable || !dry ||
      (rideGoalY_ && c_.groundGoal && !c_.groundGoal({goal_.x, *rideGoalY_, goal_.z}))) {
    ride_ = Ride::No;
    return false;
  }
  if (rideAskedMs_ < 0) {
    rideAskedMs_ = now;
    replan(p);
  } else if (searching_) {
    search();
  }
  if (searching_ && now - rideAskedMs_ < c_.rideSearchMs) return true;
  bool dryRoute = !searching_ && planKnown_ && std::none_of(legs_.begin(), legs_.end(), [](const NavLeg& l) { return l.swim; });
  double path = dryRoute ? groundAhead(p) : 0;
  auto flight = flightPlan_;
  if (flight.cruiseY <= 0) flight.cruiseY = p.y + c_.flight.altitudeM;
  if (c_.shapeFlight) c_.shapeFlight(flight, p);
  double mps = r->flyMps() > 0 ? r->flyMps() : 7.5;
  double fly = flightSeconds(d2(p, goal_.x, goal_.z), flight.cruiseY - p.y, mps);
  double ride = path / r->config().speedMps + r->config().getOnOffS;
  bool chosen = path >= r->config().minM && ride < fly;
  ride_ = chosen ? Ride::Chosen : Ride::No;
  bus_.emit(ev::NavRideChoice{purpose_, chosen ? "mount" : "air", dryRoute ? static_cast<int>(ride) : 0, static_cast<int>(fly),
                              static_cast<int>(path)});
  if (!chosen) {
    legs_.clear();
    leg_ = 0;
    searching_ = false;
    planDue_ = true;
  }
  return false;
}

bool Navigator::launching(const NavView& v) {
  const auto& p = v.position;
  bool swimming = v.motion && v.motion->env == 1, airborne = v.motion && v.motion->env == 2;
  if (!launchAsked_) {
    launchAsked_ = true;
    if (!airborne && c_.launchSpot) launch_ = c_.launchSpot(p, goal_, swimming);
    if (!launch_) return false;
    launchMs_ = clock_.monoMs();
    bus_.emit(ev::NavFlyLaunch{purpose_, launch_->reason, launch_->at.x, launch_->at.z});
    dest_ = {launch_->at.x, p.y, launch_->at.z};
    replan(p);
    return true;
  }
  if (!launch_) return false;
  bool there = d2(p, launch_->at.x, launch_->at.z) <= c_.arriveM;
  if (!there && recoveries_ < 3 && clock_.monoMs() - launchMs_ < c_.launchTimeoutMs) return true;
  launch_.reset();
  dest_ = {goal_.x, p.y, goal_.z};
  step_ = recoveries_ = detours_ = 0;
  detour_.reset();
  searching_ = false;
  return false;
}

void Navigator::startFlight(const platform::Vec3& from) {
  flightPlan_.goal = {goal_.x, dest_.y, goal_.z};
  if (c_.shapeFlight) c_.shapeFlight(flightPlan_, from);
  flight_.start(flightPlan_, from);
}

void Navigator::arrived(int recoveries) {
  status_ = Status::Arrived;
  auto points = static_cast<int>(walked_.size());
  if (points && trails_.add(std::exchange(walked_, {}))) {
    const auto& t = trails_.all().back();
    trailsChanged_ = true;
    bus_.emit(ev::NavTrailLearned{points, t.back().first, t.back().second});
  }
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

void Navigator::stepTo(const platform::Vec3& p, float dx, float dz, double m) {
  detour_ = NavLeg{p.x + dx * static_cast<float>(m), p.z + dz * static_cast<float>(m), false};
  lastMoveMs_ = 0;
}

std::string Navigator::recoveryStep(const NavView& v) {
  const auto& p = v.position;
  // Pressed against something the first side may be the closed one: both, wider each time.
  float side = recoveries_ % 2 ? 1.0F : -1.0F;
  auto aside = [&](double times) {
    stepTo(p, -aheadZ_ * side, aheadX_ * side, c_.stepAsideM * times);
    return "step_aside";
  };
  switch (step_) {
    case 1: {
      if (signal_ != "no_progress") {
        replan(p);  // in the water, down a slope: a new way from here
        return "replan";
      }
      for (auto it = recent_.rbegin(); it != recent_.rend(); ++it)
        if (d2(p, it->x, it->z) >= c_.backOffM) {
          detour_ = NavLeg{it->x, it->z, false};
          lastMoveMs_ = 0;
          return "back_off";
        }
      stepTo(p, -aheadX_, -aheadZ_, c_.backOffM);
      return "back_off";
    }
    case 2:
    case 3: return aside(1);
    case 4:
      if (v.motion && v.motion->mode == 4) return "";  // no jumping while sliding
      exec_.jump();
      stepTo(p, aheadX_, aheadZ_, c_.backOffM);
      return "jump";
    case 5:
    case 6: return aside(2);
    case 7:
    case 8: return aside(3);
    case 9:
      if (!c_.allowRecall || !teleport_.allowed() || !recallReady()) return "";
      exec_.stop();
      exec_.castSkill(c_.recallSkill);
      holdUntilMs_ = clock_.monoMs() + c_.recallHoldMs;
      recallFrom_ = p;
      return "recall";
    default: return "exhausted";
  }
}

bool Navigator::samePlaceTooLong(const platform::Vec3& p) {
  auto now = clock_.monoMs();
  if (!stuckAt_ || d2(p, stuckAt_->x, stuckAt_->z) > c_.samePlaceM) stuckAt_ = p, stuckMs_ = now;
  return now - stuckMs_ >= c_.blockedMs || recoveries_ >= c_.maxRecoveries;
}

void Navigator::recover(const NavView& v, const std::string& signal) {
  const auto& p = v.position;
  signal_ = signal;
  ++recoveries_;
  walked_.clear();
  if (launch_ && recoveries_ >= 3) return;  // no way to that spot: launching() takes off from here
  if (ride_ == Ride::Chosen && recoveries_ >= 2) return flyInstead();
  float tx = detour_ ? detour_->x : leg_ < legs_.size() ? legs_[leg_].x : dest_.x;
  float tz = detour_ ? detour_->z : leg_ < legs_.size() ? legs_[leg_].z : dest_.z;
  auto len = static_cast<float>(std::max(1e-3, d2(p, tx, tz)));
  float dx = (tx - p.x) / len, dz = (tz - p.z) / len;
  if (!detour_) aheadX_ = dx, aheadZ_ = dz;
  if (signal == "no_progress") learnAhead({p.x + dx * c_.hazardAhead, p.z + dz * c_.hazardAhead, c_.hazardR});
  constexpr int kRecallStep = 9;
  if (samePlaceTooLong(p)) step_ = std::max(step_, kRecallStep - 1);
  std::string name;
  while (name.empty()) {
    ++step_;
    name = recoveryStep(v);
  }
  attempts_.push_back(name);
  if (name == "exhausted") return fail("blocked", p);
  bus_.emit(ev::NavStuck{purpose_, name, signal, p.x, p.z});
  progressMs_ = clock_.monoMs();
  best_ = legDist(p);
}

void Navigator::remember(const NavView& v) {
  const auto& p = v.position;
  constexpr double kStrideM = 2, kJumpM = 30;
  constexpr std::size_t kRecent = 16;
  if (!recent_.empty() && d2(p, recent_.back().x, recent_.back().z) > kJumpM) recent_.clear(), walked_.clear();
  if (recent_.empty() || d2(p, recent_.back().x, recent_.back().z) >= kStrideM) {
    recent_.push_back(p);
    if (recent_.size() > kRecent) recent_.erase(recent_.begin());
    if (!recoveries_ && passThroughHazards(hazards_, p, searchFrom_)) hazardsChanged_ = true;
  }
  if (v.motion && v.motion->env != 0)
    walked_.clear();
  else if (walked_.empty() || d2(p, walked_.back().first, walked_.back().second) >= TrailBook::kStepM)
    walked_.emplace_back(p.x, p.z);
}

bool Navigator::followTrail(const platform::Vec3& from) {
  if (trailTried_ || (!recoveries_ && !troubleBetween(hazards_, from, dest_))) return false;
  auto t = trails_.follow(from, dest_);
  if (t.empty()) return false;
  trailTried_ = true;
  for (auto [x, z] : t) legs_.push_back({x, z, false});
  bus_.emit(ev::NavTrailFollowed{purpose_, static_cast<int>(t.size()), t.front().first, t.front().second});
  return true;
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
    failure_ = "no_advice";
    bus_.emit(ev::NavFailed{purpose_, "no_advice", p.x, p.z});
  }
  if (status_ != Status::Moving || holding(v) || teleportTick(v)) return status_;
  if (flight_.active()) {
    flightTick(v);
    return status_;
  }
  if (!travelDecided_ && teleport_.planned() && !teleport_.active()) {
    bool fly = c_.allowFly && !flyDisabled_ && (launch_ || forceFly_ || d2(p, goal_.x, goal_.z) >= c_.flyMinWalkM);
    if (fly && choosingRide(v)) return status_;
    fly = fly && ride_ != Ride::Chosen;
    bool launch = fly && launching(v);
    if (fly && !launch && !afoot()) {
      forceFly_ = true;  // decided: the takeoff waits for the mount
      return status_;
    }
    travelDecided_ = !launch;
    if (fly && travelDecided_) {
      startFlight(p);
      return status_;
    }
  }
  if (!teleport_.active() && d2(p, dest_.x, dest_.z) <= c_.arriveM) {
    if (afoot()) arrived(recoveries_);
  } else if (!planDue_ || teleport_.planned()) {  // else the teleport context comes next tick
    if (planDue_ || (searching_ && d2(p, searchFrom_.x, searchFrom_.z) > c_.searchDriftM))
      replan(p);
    else if (searching_)
      search();
    if (!searching_) walk(v);
  }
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
  if (now - progressMs_ < 1 || windowMs_ != progressMs_) windowStart_ = p, windowMs_ = progressMs_, windowFarM_ = 0;
  windowFarM_ = std::max(windowFarM_, d2(p, windowStart_.x, windowStart_.z));
  if (double d = legDist(p); d < best_ - c_.progressM) {
    best_ = d;
    progressMs_ = now;
  } else if (now - progressMs_ > (detour_ ? c_.stepMs : c_.progressMs)) {
    // Back where it was already not closing in: it goes to and fro before a wall, that is no detour.
    bool toAndFro =
        std::any_of(replannedAt_.begin(), replannedAt_.end(), [&](const auto& q) { return d2(p, q.x, q.z) < c_.sameTurnM; });
    if (windowFarM_ > c_.movingM && !detour_ && !toAndFro && detours_ < c_.maxDetours) {
      // Walking, just not closer to this leg (the Client paths around something): re-plan, no hazard.
      ++detours_;
      replannedAt_.push_back(p);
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
  if (inSaddle(v)) return;
  remember(v);
  // Leg reached. Past the last one only the arrival counts: "reached" there would restart the move every
  // tick between arriveM and legReachM, for ever.
  if ((detour_ || leg_ < legs_.size()) && legDist(p) <= c_.legReachM) {
    if (detour_) {
      detour_.reset();
      replan(p);
      if (searching_) return;
    } else {
      lastGood_ = p;
      ++leg_;
      detours_ = 0;
      if (!stuckAt_ || d2(p, stuckAt_->x, stuckAt_->z) > c_.samePlaceM) step_ = 0;
      signal_.clear();
    }
    progressMs_ = now;
    best_ = legDist(p);
    lastMoveMs_ = 0;
  }
  if (!watchProgress(v) || searching_) return;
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
      status_ = Status::Moving;
      step_ = 0;
      ride_ = Ride::No;
      travelDecided_ = afoot();
      forceFly_ = forceFly_ || !travelDecided_;  // off the mount first: tick() takes off then
      if (travelDecided_) startFlight(p);
    }
  } else if (a.action == "recall") {
    if (!teleport_.allowed())
      ok = false, reason = "teleports are the user's to allow";
    else if (!recallReady())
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
