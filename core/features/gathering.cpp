#include "features/gathering.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

using game::distance2d;
namespace ev = tcg::events;

namespace {
constexpr double kNoMineS = 1e9;
constexpr std::int64_t kPlayerDeathMs = 30'000;
constexpr int kTurnedBackMax = 2;           // hit on the way down to one Mine: come back to it this often
constexpr std::int64_t kAttackerMs = 3000;  // had us as target this lately: the hit may be its
double round1(double v) { return std::round(v * 10) / 10; }
const game::Mine* findById(const std::vector<game::Mine>& mines, std::uint32_t id) {
  for (auto& m : mines)
    if (m.id == id) return &m;
  return nullptr;
}
std::string nameOf(const game::MineInfo* info) { return info ? std::string(info->name) : std::string("?"); }
}  // namespace

GatheringEngine::GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus,
                                 const platform::Clock& clock)
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {
  planner_.area = c_.area;
  planner_.dangers = c_.dangers;
  planner_.categories = c_.categories;
  planner_.weights = c_.weights;
  planner_.mineTids = c_.mineTids;
  if (c_.flyMinM > 0) planner_.gatherSeconds = c_.flyClearanceM > 0 ? c_.gatherOnlyS : c_.flyGatherS;
  planner_.travelSeconds = [this](Point2 from, Point2 to) { return travelSeconds(from, to); };
  setMemory(c_.memory);
}

void GatheringEngine::setMemory(const RouteMemory* memory) {
  c_.memory = memory;
  planner_.placeSeconds = nullptr;
  if (!memory && !c_.yieldToPlayers && !c_.watchMonsters) return;
  planner_.placeSeconds = [this](const MapCandidate& m) {
    Point2 at{static_cast<double>(m.x), static_cast<double>(m.z)};
    return (c_.memory ? c_.memory->at(m.x, m.z, clock_.epochMs()).extraS : 0) + rivals_.extraSeconds(at, clock_.monoMs()) +
           (c_.watchMonsters ? book_->guardedSeconds(keyOf(m)) : 0);
  };
}

// Along the course really flown: a Mine behind an avoid zone can be 229 m away and 1,700 m to fly
// (2026-12-22).
double GatheringEngine::travelSeconds(Point2 from, Point2 to) const {
  double straightM = std::hypot(to.x - from.x, to.z - from.z);
  if (!c_.nav || c_.flyMinM <= 0 || straightM <= c_.flyMinM) return straightM / planner_.walkSpeedMps;
  auto path = course(from, to);
  auto mineY = c_.ground ? c_.ground(static_cast<float>(to.x), static_cast<float>(to.z)) : std::nullopt;
  if (c_.flyClearanceM <= 0 || !mineY)
    return c_.flyOverheadS + pathLengthM(from, path) / c_.flySpeedMps + static_cast<double>(path.size() - 1) * c_.flyLegS;
  // With heights: every climb and descent too, or the Mine across a mountain looks close (it climbed
  // 230 m for one 446 m away, 2026-12-22).
  double y = hostY_, seconds = 0;
  for (const auto& p : path) {
    double cruise = cruiseY(from, y, p);
    seconds += c_.flyLegS + (std::fabs(cruise - y) + std::hypot(p.x - from.x, p.z - from.z)) / c_.climbSpeedMps;
    y = cruise;
    from = {p.x, p.z};
  }
  return seconds + std::max(0.0, y - *mineY) / c_.climbSpeedMps;
}

// Round the avoid zones along the drawn trails; when nothing was drawn in the way, round what is
// slower to climb over.
std::vector<AirPoint> GatheringEngine::course(Point2 from, Point2 to) const {
  auto path = airPath(c_.air, from, to);
  if (!c_.flyAround || !lowFlight() || path.size() != 1 || path[0].alt > 0) return path;
  auto mineY = c_.ground ? c_.ground(static_cast<float>(to.x), static_cast<float>(to.z)) : std::nullopt;
  if (!mineY) return path;
  auto allowed = [&](Point2 via) {
    // segmentClear lets a leg end inside a zone (a Mine can stand in one); a detour must not.
    return std::none_of(c_.air.avoid.begin(), c_.air.avoid.end(), [&](const auto& zone) { return insidePolygon(zone, via); }) &&
           segmentClear(c_.air, from, via) && segmentClear(c_.air, via, to);
  };
  AirCost cost{c_.flyClearanceM, c_.climbSpeedMps, c_.flyLegS};
  if (auto via = wayAround(c_.ground, cost, from, hostY_, to, *mineY, allowed)) path.insert(path.begin(), {via->x, via->z, 0});
  return path;
}

const char* GatheringEngine::phaseName(Phase p) {
  switch (p) {
    case Phase::Stopped: return "stopped";
    case Phase::Paused: return "paused";
    case Phase::Planning: return "planning";
    case Phase::Traveling: return "traveling";
    case Phase::Waiting: return "waiting";
    case Phase::Approaching: return "approaching";
    case Phase::Gathering: return "gathering";
    case Phase::Patrolling: return "patrolling";
    case Phase::Evading: return "evading";
    case Phase::Hiding: return "hiding";
  }
  return "?";
}

void GatheringEngine::start() {
  if (phase_ != Phase::Stopped) return;
  if (c_.area.size() < 3 && c_.waypoints.empty()) return;
  sessionId_ = "R" + platform::stampUtc(clock_.epochMs());
  sessionStartMs_ = clock_.monoMs();
  sessionGathered_ = sessionFailed_ = 0;
  evades_ = 0;
  waypoint_ = 0;
  plan_.reset();
  phase_ = idlePhase();
  bus_.emit(ev::RouteSessionStarted{sessionId_, static_cast<std::int64_t>(c_.area.size()),
                                    static_cast<std::int64_t>(c_.waypoints.size())});
}

void GatheringEngine::stop(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  target_.reset();
  plan_.reset();
  hide_.reset();
  killer_.reset();
  riseAgain_ = false;
  cancelFlight();
  exec_.stop();
  bus_.emit(ev::RouteSessionEnded{sessionId_, sessionGathered_, sessionFailed_, clock_.monoMs() - sessionStartMs_, reason});
}

void GatheringEngine::setPaused(bool paused) {
  if (phase_ == Phase::Stopped) return;
  if (paused && phase_ != Phase::Paused) {
    riseAgain_ = phase_ == Phase::Evading && navUsed_ && !target_;
    cancelFlight(!c_.stayAirborne);  // a Challenge is answered from the air too
    resumePhase_ = phase_;
    phase_ = Phase::Paused;
  } else if (!paused && phase_ == Phase::Paused) {
    // A Gathering interrupted by a Challenge restarts its approach; nothing is counted.
    if (target_) {
      target_->again(clock_.monoMs());
      phase_ = Phase::Approaching;
    } else {
      phase_ = idlePhase();
      plan_.reset();
    }
    lastMoveMs_ = 0;
    waypointProgressMs_ = clock_.monoMs();
    bestWaypointDist_ = 1e9;
  }
}

void GatheringEngine::died(const platform::Vec3& at) {
  // Killed by a player: the place is not the danger.
  killer_ = c_.fleePlayers && !hide_ ? hostiles_.killed(at, clock_.monoMs()) : std::nullopt;
  if (!killer_ && !hide_ && !hostiles_.struckWithin(kPlayerDeathMs, clock_.monoMs()))
    planner_.dangers.push_back({at.x, at.z, c_.deathDangerM});
  cancelFlight(false);
  if (c_.watchMonsters && target_ && target_->key) book_->visited(*target_->key, true);
  target_.reset();  // not back to the Mine it died for
  ticks_.clear();
  riseAgain_ = false;
  evades_ = 0;
  plan_.reset();
  if (phase_ == Phase::Paused) resumePhase_ = idlePhase();
}

const std::vector<game::Mine>* GatheringEngine::minesFor(const WorldView& view) {
  minesKnown_ = true;
  if (view.mines) {
    lastMines_ = *view.mines;
    lastMinesMs_ = clock_.monoMs();
    return &lastMines_;
  }
  // The table is rewritten while the server streams objects; tolerate short gaps.
  if (clock_.monoMs() - lastMinesMs_ <= 2000) return &lastMines_;
  // No object table for a while (2026-12-21: none readable after a login, the Route froze in
  // planning): go on with no visible Mines; the map list and the waypoints still lead somewhere.
  lastMines_.clear();
  minesKnown_ = false;
  return &lastMines_;
}

void GatheringEngine::tick(const WorldView& view) {
  if (phase_ == Phase::Stopped || phase_ == Phase::Paused) {
    lastHp_.reset();  // what is lost meanwhile is no hit of the tick after
    ticks_.clear();
    heldMs_ = stuckForMs_ = 0;
    return;
  }
  if (!view.host || !view.action) return;
  const auto* mines = minesFor(view);
  if (!mines) return;
  motion_ = view.motion;
  flySpeedMps_ = view.flySpeedMps;
  list_ = view.mapList ? &*view.mapList : nullptr;
  hostY_ = view.host->position.y;
  // In the air outside a flight of ours (a cancelled flight, a relog mid-air): try to land a few
  // times; no Mine can be gathered from the air. A refused landing must not freeze the Route
  // (2026-12-21: it hovered over mobs until it died), so after landTries it carries on.
  // A jump or a fall while walking is "air" for a moment too, and land is the flight toggle: it
  // would take off (2026-12-21). Only air that lasts is a real flight.
  bool inAir = motion_ && motion_->env == 2 && !navUsed_ && !c_.stayAirborne;
  if (!inAir)
    airSinceMs_ = 0;
  else if (!airSinceMs_)
    airSinceMs_ = clock_.monoMs();
  if (inAir && clock_.monoMs() - airSinceMs_ >= c_.airConfirmMs) {
    if (landTries_ < c_.landTries) {
      if (clock_.monoMs() - lastLandMs_ >= c_.landRetryMs) {
        lastLandMs_ = clock_.monoMs();
        ++landTries_;
        exec_.land();
      }
      return;
    }
  } else {
    landTries_ = 0;
  }
  if (view.monsters) guards_.observe(*view.monsters, view.selfId, clock_.monoMs());
  noteGuards();
  if (view.players) rivals_.observe(*view.players, clock_.monoMs());
  if (std::exchange(riseAgain_, false) && c_.nav && !hide_) riseHere(*view.host);
  if (fleePlayers(view)) return;
  if (handleHit(view)) return;
  watchStuck(view.host->position);
  if (heldByGather(*view.action)) return;

  bool usable = view.mapList.has_value();
  if (usable == patrolMode_) {
    patrolMode_ = !usable;
    bus_.emit(ev::RouteFallback{sessionId_, patrolMode_, patrolMode_ ? "map list unavailable" : "map list back"});
    if (!target_) {
      plan_.reset();
      if (phase_ != Phase::Evading) phase_ = idlePhase();
      lastMoveMs_ = 0;
    }
  }
  static const std::vector<MapCandidate> kEmpty;
  const auto& list = usable ? *view.mapList : kEmpty;
  if (usable) observeRespawns(list);

  switch (phase_) {
    case Phase::Planning: plan(*view.host, list); break;
    case Phase::Traveling: travel(*view.host, *mines, list); break;
    case Phase::Waiting: wait(*view.host, *mines, list); break;
    case Phase::Patrolling: patrol(*view.host, *mines); break;
    case Phase::Approaching: approach(*view.host, *mines, *view.action); break;
    case Phase::Gathering: gather(*view.host, *mines, *view.action); break;
    case Phase::Evading: evading(*view.host); break;
    case Phase::Hiding: hiding(*view.host); break;
    default: break;
  }
}

bool GatheringEngine::fleePlayers(const WorldView& view) {
  if (!c_.fleePlayers || !view.host || view.hp.value_or(1) <= 0) return false;
  constexpr double kHitPart = 0.05;  // less may be a lasting effect of a monster long gone
  constexpr std::int64_t kMonsterMs = 3000;
  auto now = clock_.monoMs();
  const auto& at = view.host->position;
  if (view.players) hostiles_.observe(*view.players, view.selfId, now);
  int lost = lastHp_ && view.hp ? *lastHp_ - *view.hp : 0;
  bool hard = lost > 0 && lost >= view.maxHp.value_or(0) * kHitPart;
  auto by = hard && !guards_.anyAttacks(now, kMonsterMs) ? hostiles_.struck(at, now) : std::nullopt;
  if (by)
    bus_.emit(
        ev::RoutePlayerAttack{sessionId_, by->id, round1(by->distanceM), view.hp.value_or(0), lost, round1(at.x), round1(at.z)});
  // Struck where it only waits: nothing else would move it, and handleHit takes it for on its way out.
  bool idle = phase_ == Phase::Waiting || phase_ == Phase::Planning || phase_ == Phase::Patrolling;
  bool struckIdle = by && idle && !navUsed_ && !running();
  if (by) runMs_ = now;
  if (killer_ && view.hp) {
    auto from = *killer_;
    killer_.reset();
    hide(*view.host, from);
  }
  if (hide_) return false;
  auto near = by ? by : hostiles_.inView(at, now);
  bool hunted = near && hostiles_.hunts(near->id) && !safeZones_.empty() && c_.nav;
  bool atMine = phase_ == Phase::Approaching || phase_ == Phase::Gathering || (phase_ == Phase::Evading && target_);
  bool there = phase_ == Phase::Traveling && plan_ &&
               hostiles_.holds({static_cast<double>(plan_->mine.x), static_cast<double>(plan_->mine.z)}, now);
  if (!(atMine && near) && !there && !hunted && !struckIdle) return false;
  bus_.emit(ev::RoutePlayerAvoided{sessionId_, near ? near->id : 0, near ? round1(near->distanceM) : 0.0,
                                   by       ? "struck"
                                   : hunted ? "hunted"
                                   : near   ? "close"
                                            : "place",
                                   phaseName(phase_)});
  lastHp_ = view.hp;
  leaveToHostile(*view.host, hunted ? std::optional(near->id) : std::nullopt);
  return true;
}

void GatheringEngine::leaveToHostile(const game::HostState& host, std::optional<std::uint32_t> hunter) {
  auto now = clock_.monoMs();
  runMs_ = now;
  evades_ = 0;
  if (target_) {
    auto key = target_->key;
    skipUntil_[target_->mine.id] = now + c_.attackedHoldMs;
    fail("player", false);
    if (key) exclude(*key, c_.attackedHoldMs);
  }
  exec_.stop();
  if (navUsed_) cancelFlight(false);
  plan_.reset();
  phase_ = idlePhase();
  if (hunter)
    hide(host, *hunter);
  else if (c_.nav && c_.evadeHoverMs > 0 && nextMineSeconds(host) >= kNoMineS)
    riseHere(host);
}

void GatheringEngine::hide(const game::HostState& host, std::uint32_t from) {
  Point2 self{host.position.x, host.position.z};
  std::optional<Point2> theirs;
  if (auto p = hostiles_.lastSeen(from)) theirs = Point2{p->x, p->z};
  auto zone = c_.nav && c_.flyMinM > 0 ? hideout(safeZones_, self, theirs) : std::nullopt;
  if (!zone) return;
  if (navUsed_) cancelFlight(false);
  plan_.reset();
  hide_ = Hide{from, *zone, clock_.monoMs(), 0};
  phase_ = Phase::Hiding;
  bus_.emit(
      ev::RouteHide{sessionId_, from, round1(zone->x), round1(zone->z), round1(std::hypot(zone->x - self.x, zone->z - self.z))});
}

void GatheringEngine::hiding(const game::HostState& host) {
  constexpr std::int64_t kWaitMs = 600'000, kMostMs = 1'200'000;
  constexpr double kThereM = 15, kAwayM = 60;
  if (!hide_) {
    phase_ = idlePhase();
    return;
  }
  auto now = clock_.monoMs();
  double d = std::hypot(host.position.x - hide_->at.x, host.position.z - hide_->at.z);
  if (hide_->arrivedMs && d > kAwayM) hide_->arrivedMs = 0;  // died there, or was carried off
  bool waited = hide_->arrivedMs && now - hide_->arrivedMs >= kWaitMs && !hostiles_.inView(host.position, now);
  if (waited || now - hide_->startMs >= kMostMs) {
    bus_.emit(ev::RouteHideEnded{sessionId_, hide_->from, (now - hide_->startMs) / 1000, waited ? "waited" : "too_long"});
    if (navUsed_) cancelFlight(false);
    hide_.reset();
    phase_ = idlePhase();
    return;
  }
  if (hide_->arrivedMs) return;
  bool failed = false;
  const Point2 at = hide_->at;  // a copy: flyLeg starts and cancels flights
  if (flyLeg(host, at.x, at.z, failed)) return;
  if (d <= kThereM && hide_) hide_->arrivedMs = now;
}

// HP dropped since the last tick. true: the tick is over.
bool GatheringEngine::handleHit(const WorldView& view) {
  if (!view.hp || !view.host) return false;
  int lost = lastHp_ ? *lastHp_ - *view.hp : 0;
  lastHp_ = view.hp;
  if (view.maxHp && *view.maxHp > 0) {
    double part = static_cast<double>(*view.hp) / *view.maxHp;
    recovering_ = part < (recovering_ ? c_.recoverAbove : c_.recoverBelow);
  }
  if (lost <= 0) return false;
  if (hide_ || (running() && !target_)) return false;  // on the way out already: no climb, no new start
  if (bear(view, lost)) return false;
  bool wasHigh = hitWithin(c_.highAfterHitMs);
  lastHitMs_ = clock_.monoMs();
  bool airborne = motion_ && motion_->env == 2;
  // Still flying down to a Mine far ahead: the hit comes from the place left behind, not from the
  // Mine's monsters (three good Mines were dropped so, 2026-12-22). Up, then back to it.
  bool onTheWay =
      target_ && !target_->seenGather && airborne && distance2d(view.host->position, target_->mine.position) > c_.descentNearM;
  if (lowFlight() && onTheWay) {
    hitInFlight();
    return true;
  }
  if (lowFlight() && navUsed_ && phase_ == Phase::Traveling && !wasHigh) {
    cancelFlight(false);  // the leg starts again, higher
    return false;
  }
  // Attacked on the ground: fly up out of reach, hover, come back (the user's way: the monster
  // loses its target, no fight).
  bool grounded = !navUsed_ && (c_.stayAirborne || !airborne);
  bool busy =
      phase_ == Phase::Approaching || phase_ == Phase::Gathering || phase_ == Phase::Traveling || phase_ == Phase::Waiting;
  if (!grounded || !busy || c_.evadeHoverMs <= 0 || !c_.nav) return false;
  if (!target_ && mustRise(view.host->position, {view.host->position.x, view.host->position.z}))
    return false;  // about to fly up; hit up there too, it gives the Mine up
  bool low = view.maxHp && tooHurt(*view.hp, *view.maxHp, lost);
  evade(*view.host, *view.hp, lost, low ? "low_hp" : "hit");
  return true;
}

bool GatheringEngine::bear(const WorldView& view, int lost) {
  if (c_.evadeHp <= 0) return false;
  bool tick = ticks_.add(lost, clock_.monoMs());
  if (!view.host || !view.hp || !view.maxHp) return false;
  // Up there with no Mine begun, leaving would not end a lasting effect, only drop the Mine ahead.
  if (tooHurt(*view.hp, *view.maxHp, lost)) return tick && !target_ && motion_ && motion_->env == 2;
  if (tick) return true;
  if (phase_ != Phase::Gathering || !target_) return false;
  if (c_.watchMonsters && !target_->seenGather && !(view.action && view.action->kind == game::ActionKind::Gathering)) {
    // On the way down: only a kind known to cancel, or an unknown one met far from the Mine, turns it back.
    auto kind = attackersKind(*target_, kAttackerMs);
    bool near = distance2d(view.host->position, target_->mine.position) <= c_.descentNearM;
    return kind == MobBook::Kind::Harmless || (kind == MobBook::Kind::Unknown && near);
  }
  bool running = view.action && view.action->kind == game::ActionKind::Gathering;
  if (!running && !target_->seenGather) return false;  // hit before the gather began
  constexpr std::int64_t kBorneMs = 500;
  auto now = clock_.monoMs();
  if (running && target_->hitMs && now - target_->hitMs >= kBorneMs) judgeHit(false);
  lastHitMs_ = now;
  if (target_) {
    target_->hitMs = now;
    target_->hitLost = lost;
    target_->hitJudged = false;
  }
  return true;  // gather() sees whether it was cancelled
}

bool GatheringEngine::cancelledByHit(const Target& t) const {
  // The server sends the HP once a second, the end of the gather at once: the cancel is seen before its hit.
  constexpr std::int64_t kHpLagMs = 1100;
  return t.hitMs && t.actionEndMs && t.actionEndMs - t.hitMs >= -kHpLagMs && t.actionEndMs - t.hitMs <= c_.cancelWindowMs &&
         clock_.monoMs() - t.actionEndMs >= c_.cancelConfirmMs;
}

// The next Mine was nearer than flyMinM, so no flight took it up, and it stood there "waiting up high"
// on the ground, being hit for 2 minutes (2026-12-22 02:14 UTC).
// Measured over the real ground, as cruiseY does: against the last Mine's height it was never high
// enough, and a flight began and ended every tick for 23 s (2026-12-22 02:21 UTC).
bool GatheringEngine::mustRise(const platform::Vec3& at, Point2 to) const {
  constexpr double kNearCruiseM = 10;
  if (!stayUp() || !motion_ || motion_->env != 2) return false;
  auto top = highestGround(c_.ground, {at.x, at.z}, to);
  return top && at.y < *top + c_.flyAltitudeM - kNearCruiseM;
}

void GatheringEngine::hitInFlight() {
  if (!target_) return;
  auto key = target_->key;
  exec_.stop();
  fail("hit_on_the_way", false);
  if (key && ++turnedBack_[*key] <= kTurnedBackMax) excludedUntil_.erase(*key);  // else held a while, as a gone one
}

// ---------------------------------------------------------------- normal mode

void GatheringEngine::exclude(const MapKey& key, std::int64_t forMs) { excludedUntil_[key] = clock_.monoMs() + forMs; }

std::set<MapKey> GatheringEngine::excluded() const {
  std::set<MapKey> out;
  auto now = clock_.monoMs();
  for (auto& [k, until] : excludedUntil_)
    if (now < until) out.insert(k);
  return out;
}

void GatheringEngine::plan(const game::HostState& host, const std::vector<MapCandidate>& list) {
  auto p = planNext(planner_, {host.position.x, host.position.z}, list, heldFrom(list));
  if (!p) {  // nothing in the Area yet: keep looking at the next list
    cancelFlight(!c_.stayAirborne);
    return;
  }
  bool changed = !plan_ || keyOf(plan_->mine) != keyOf(p->mine) || plan_->available != p->available;
  plan_ = p;
  planMs_ = clock_.monoMs();
  arrivedMs_ = 0;
  bestPlanDist_ = 1e9;
  planProgressMs_ = planMs_;
  lastMoveMs_ = 0;
  phase_ = p->available ? Phase::Traveling : Phase::Waiting;
  if (!changed) return;
  bus_.emit(ev::RouteTargetChosen{sessionId_, p->mine.tid, nameOf(p->mine.info), double(p->mine.x), double(p->mine.z),
                                  round1(p->distanceM), p->available ? 0 : (p->mine.remainingMs + 999) / 1000,
                                  p->availableCount});
  logDecision(host, *p, list);
  if (p->passed && c_.memory) reportPassed(*p, *p->passed);
}

void GatheringEngine::logDecision(const game::HostState& host, const Plan& chosen, const std::vector<MapCandidate>& list) {
  using nlohmann::json;
  constexpr std::size_t kNearest = 8;
  Point2 from{host.position.x, host.position.z};
  auto survey = surveyMines(planner_, from, list, excluded(), kNearest);
  auto describe = [](const MapCandidate& m, double distanceM, double seconds) {
    json j = {{"tid", m.tid}, {"x", m.x}, {"z", m.z}, {"distance_m", round1(distanceM)}};
    j["remaining_s"] = m.remainingMs > 0 ? (m.remainingMs + 999) / 1000 : 0;
    if (seconds > 0) j["expected_s"] = round1(seconds);
    return j;
  };
  json counts = json::object(), nearest = json::array();
  for (auto state : {MineState::Available, MineState::Respawning, MineState::Held, MineState::Danger})
    counts[mineStateName(state)] = survey.counts[state];
  for (const auto& n : survey.nearest) {
    if (keyOf(n.mine) == keyOf(chosen.mine)) continue;
    auto j = describe(n.mine, n.distanceM, n.seconds);
    j["state"] = mineStateName(n.state);
    nearest.push_back(std::move(j));
  }
  auto id = "D" + std::to_string(clock_.epochMs()) + "-" + std::to_string(++decisionSeq_);
  bus_.emit(ev::RouteDecision{
      sessionId_, id, json::array({round1(host.position.x), round1(host.position.y), round1(host.position.z)}),
      describe(chosen.mine, chosen.distanceM, secondsFor(planner_, from, chosen.mine)), std::move(counts), std::move(nearest)});
}

// The Route Memory changed the choice: both Mines with their seconds, to measure what it is worth.
void GatheringEngine::noteGuards() {
  constexpr std::int64_t kEveryMs = 5000;
  auto now = clock_.monoMs();
  if (!c_.watchMonsters || !list_ || now - guardsNotedMs_ < kEveryMs) return;
  guardsNotedMs_ = now;
  for (const auto& m : *list_)
    for (auto tid : guards_.living({static_cast<double>(m.x), static_cast<double>(m.z)})) book_->livesBy(keyOf(m), tid);
}

bool GatheringEngine::tooHurt(int hp, int maxHp, int lost) const {
  constexpr double kHitsLeft = 1.5;  // 1,955 HP left, over the 30%, and the next hit took 1,757 (2026-12-23)
  return c_.evadeHp > 0 && (hp <= maxHp * c_.evadeHp || hp < lost * kHitsLeft);
}

std::set<MapKey> GatheringEngine::heldFrom(const std::vector<MapCandidate>& list) const {
  auto held = excluded();
  if (c_.fleePlayers)
    for (const auto& m : list)
      if (hostiles_.holds({static_cast<double>(m.x), static_cast<double>(m.z)}, clock_.monoMs())) held.insert(keyOf(m));
  if (!c_.yieldToPlayers) return held;
  for (const auto& m : list)
    if (m.remainingMs <= 0 && rivals_.at({static_cast<double>(m.x), static_cast<double>(m.z)}, std::nullopt, clock_.monoMs()))
      held.insert(keyOf(m));
  return held;
}

double GatheringEngine::secondsTo(const game::HostState& host, Point2 at, std::optional<double> y) const {
  if (!target_) return travelSeconds({host.position.x, host.position.z}, at);
  double up = host.position.y - y.value_or(target_->mine.position.y);  // on the way down: straight there
  return std::hypot(host.position.x - at.x, host.position.z - at.z, up) / std::max<double>(c_.climbSpeedMps, flySpeedMps_);
}

double GatheringEngine::wayLeftM(const platform::Vec3& from) const {
  if (phase_ == Phase::Traveling && plan_) return std::hypot(double(from.x) - plan_->mine.x, double(from.z) - plan_->mine.z);
  bool down = (phase_ == Phase::Approaching || phase_ == Phase::Gathering) && target_ && !target_->seenGather;
  if (!down) return 0;
  const auto& m = target_->mine.position;
  return std::hypot(from.x - m.x, from.y - m.y, from.z - m.z);
}

std::optional<Rivals::Rival> GatheringEngine::rivalAt(const game::HostState& host, const std::vector<game::Mine>& mines,
                                                      const MapCandidate& m, bool arriving) const {
  if (!c_.yieldToPlayers) return std::nullopt;
  Point2 at{static_cast<double>(m.x), static_cast<double>(m.z)};
  std::optional<double> mineY;
  if (const auto* obj = matchObject(mines, m)) mineY = obj->position.y;
  std::function<double()> eta;
  if (arriving) eta = [&] { return secondsTo(host, at, mineY); };
  return rivals_.at(at, mineY, clock_.monoMs(), eta);
}

bool GatheringEngine::yieldMine(const game::HostState& host, const std::vector<game::Mine>& mines, const MapCandidate& m,
                                bool arriving) {
  auto r = rivalAt(host, mines, m, arriving);
  if (!r) return false;
  Point2 at{static_cast<double>(m.x), static_cast<double>(m.z)};
  double ourS = r->kind == Rivals::Kind::Arriving ? secondsTo(host, at, std::nullopt) : 0;
  bus_.emit(ev::RouteRival{sessionId_, m.tid, at.x, at.z, Rivals::kindName(r->kind), r->id, round1(r->distanceM), round1(r->etaS),
                           round1(distance2d(host.position, {static_cast<float>(m.x), 0, static_cast<float>(m.z)})),
                           round1(ourS)});
  lostToPlayer(at.x, at.z);
  return true;
}

void GatheringEngine::loseTarget(const char* reason) {
  if (!target_) return;
  if (std::string_view(reason) != "rival") lostToPlayer(target_->mine.position.x, target_->mine.position.z);
  fail(reason, false);
}

void GatheringEngine::reportPassed(const Plan& p, const Plan::Passed& passed) {
  const auto& other = passed.mine;
  auto now = clock_.epochMs();
  auto risk = c_.memory->at(p.mine.x, p.mine.z, now), otherRisk = c_.memory->at(other.x, other.z, now);
  auto percent = [](double r) { return std::round(r * 100); };
  bus_.emit(ev::RouteRiskAvoided{sessionId_, p.mine.tid, double(p.mine.x), double(p.mine.z), round1(p.seconds),
                                 percent(risk.risk), round1(risk.extraS), other.tid, double(other.x), double(other.z),
                                 round1(passed.seconds), percent(otherRisk.risk), round1(otherRisk.extraS),
                                 round1(otherRisk.visits)});
}

const game::Mine* GatheringEngine::matchObject(const std::vector<game::Mine>& mines, const MapCandidate& c) const {
  const game::Mine* best = nullptr;
  double bestD = c_.objectMatchM;
  for (auto& m : mines) {
    if (m.tid != c.tid) continue;
    double d = std::hypot(double(m.position.x) - c.x, double(m.position.z) - c.z);
    if (d <= bestD) {
      bestD = d;
      best = &m;
    }
  }
  return best;
}

static const MapCandidate* findEntry(const std::vector<MapCandidate>& list, const MapKey& key) {
  for (auto& e : list)
    if (keyOf(e) == key) return &e;
  return nullptr;
}

void GatheringEngine::travel(const game::HostState& host, const std::vector<game::Mine>& mines,
                             const std::vector<MapCandidate>& list) {
  if (!plan_) {
    phase_ = Phase::Planning;
    return;
  }
  const auto m = plan_->mine;  // copies: the checks below never touch plan_ again
  const double planDistM = plan_->distanceM;
  auto key = keyOf(m);
  auto now = clock_.monoMs();
  // Someone else took it (the fresh list shows it respawning): choose again.
  if (const auto* e = findEntry(list, key); e && e->remainingMs > 0 && now - planMs_ > 1000) {
    bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "taken"});
    lostToPlayer(m.x, m.z);
    exclude(key, c_.goneHoldMs);
    cancelFlight(!c_.stayAirborne);
    phase_ = Phase::Planning;
    return;
  }
  if (yieldMine(host, mines, m, true)) {
    bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "rival"});
    exclude(key, c_.goneHoldMs);
    cancelFlight(!c_.stayAirborne);
    phase_ = Phase::Planning;
    return;
  }
  if (descendToMine(host, mines, m)) return;
  bool flightFailed = false;
  if (flyLeg(host, m.x, m.z, flightFailed)) {
    if (!flightFailed) return;
    bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "unreachable"});
    exclude(key, c_.unreachableHoldMs);
    phase_ = Phase::Planning;
    return;
  }
  if (stayUp() && motion_ && motion_->env == 2) {  // over the Mine, too hurt or just hit: wait up here
    planMs_ = planProgressMs_ = now;
    return;
  }
  double d = std::hypot(double(host.position.x) - m.x, double(host.position.z) - m.z);
  if (const auto* obj = matchObject(mines, m); obj && distance2d(host.position, obj->position) <= c_.approachStartM) {
    beginGathering(host, *obj, key);
    return;
  }
  if (d <= c_.arrivedM) {
    if (!arrivedMs_) arrivedMs_ = now;
    if (now - arrivedMs_ >= c_.notThereMs) {
      bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "not_there"});
      lostToPlayer(m.x, m.z);
      exclude(key, c_.goneHoldMs);
      phase_ = Phase::Planning;
    }
    return;
  }
  if (d < bestPlanDist_ - 1.0) {
    bestPlanDist_ = d;
    planProgressMs_ = now;
  }
  auto limitMs = static_cast<std::int64_t>(planDistM / c_.minTravelSpeedMps * 1000) + 30'000;
  if (now - planMs_ > limitMs || now - planProgressMs_ > c_.noProgressMs) {
    bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "unreachable"});
    // The auto-move found no path: the neighbours are almost always behind the same obstacle.
    for (const auto& e : list)
      if (std::hypot(double(e.x - m.x), double(e.z - m.z)) <= c_.unreachableClusterM) exclude(keyOf(e), c_.unreachableHoldMs);
    exclude(key, c_.unreachableHoldMs);
    phase_ = Phase::Planning;
    return;
  }
  sendMove({static_cast<float>(m.x), host.position.y, static_cast<float>(m.z)}, false);
}

void GatheringEngine::wait(const game::HostState& host, const std::vector<game::Mine>& mines,
                           const std::vector<MapCandidate>& list) {
  // Never wait while any Mine is available: re-plan every tick (cheap, list is small).
  auto p = planNext(planner_, {host.position.x, host.position.z}, list, heldFrom(list));
  if (!p) {
    cancelFlight(!c_.stayAirborne);  // nobody would tick it: it would go on climbing
    return;
  }
  if (p->available || !plan_ || keyOf(p->mine) != keyOf(plan_->mine)) {
    plan(host, list);
    return;
  }
  plan_->mine.remainingMs = p->mine.remainingMs;
  const auto target = plan_->mine;  // copy: flyLeg and plan() may reset plan_
  if (bool failed = false; flyLeg(host, target.x, target.z, failed)) {
    if (failed) {
      exclude(keyOf(target), c_.unreachableHoldMs);
      phase_ = Phase::Planning;
    }
    return;
  }
  if (const auto* obj = matchObject(mines, target); obj && p->mine.remainingMs <= 0 && !stayUp()) {
    beginGathering(host, *obj, keyOf(target));
    return;
  }
  double d = std::hypot(double(host.position.x) - target.x, double(host.position.z) - target.z);
  if (d > c_.arrivedM) sendMove({static_cast<float>(target.x), host.position.y, static_cast<float>(target.z)}, false);
}

void GatheringEngine::observeRespawns(const std::vector<MapCandidate>& list) {
  auto now = clock_.monoMs();
  for (auto it = gatheredAt_.begin(); it != gatheredAt_.end();) {
    const auto* e = findEntry(list, it->first);
    if (e && e->remainingMs > 0) {
      bus_.emit(ev::MapRespawnObserved{e->tid, nameOf(e->info), (e->remainingMs + now - it->second + 500) / 1000});
      it = gatheredAt_.erase(it);
    } else if (now - it->second > 15 * 60'000) {
      it = gatheredAt_.erase(it);
    } else {
      ++it;
    }
  }
}

// ---------------------------------------------------------------- fallback patrol

std::optional<game::Mine> GatheringEngine::nearbyMine(const game::HostState& host, const std::vector<game::Mine>& mines) const {
  std::optional<game::Mine> best;
  double bestD = c_.radiusM;
  auto now = clock_.monoMs();
  for (auto& m : mines) {
    if (!m.info || !c_.categories.count(m.info->category) || weightOf(planner_, m.info->category) <= 0) continue;
    if (!c_.mineTids.empty() && !c_.mineTids.count(m.info->tid)) continue;
    if (c_.area.size() >= 3 && !insidePolygon(c_.area, {m.position.x, m.position.z})) continue;
    auto skip = skipUntil_.find(m.id);
    if (skip != skipUntil_.end() && now < skip->second) continue;
    if (hostiles_.holds({m.position.x, m.position.z}, now)) continue;
    double d = distance2d(host.position, m.position);
    if (d <= bestD) {
      bestD = d;
      best = m;
    }
  }
  return best;
}

void GatheringEngine::patrol(const game::HostState& host, const std::vector<game::Mine>& mines) {
  // Between waypoints by air too; Mines are only looked for on the ground.
  if (!c_.waypoints.empty() && navUsed_) {
    bool failed = false;
    if (flyLeg(host, c_.waypoints[waypoint_].x, c_.waypoints[waypoint_].z, failed) && !failed) return;
    if (failed) {
      bus_.emit(ev::RouteWaypointSkipped{sessionId_, static_cast<std::int64_t>(waypoint_), 0});
      waypoint_ = (waypoint_ + 1) % c_.waypoints.size();
      bestWaypointDist_ = 1e9;
      waypointProgressMs_ = clock_.monoMs();
      return;
    }
  }
  if (stayUp() || hostiles_.inView(host.position, clock_.monoMs())) return;  // hurt, just hit, or hunted: not down to a Mine
  if (auto mine = nearbyMine(host, mines)) {
    beginGathering(host, *mine, std::nullopt);
    return;
  }
  if (c_.waypoints.empty()) return;  // nowhere to patrol: wait for the map list
  if (bool failed = false; flyLeg(host, c_.waypoints[waypoint_].x, c_.waypoints[waypoint_].z, failed)) {
    if (failed) {
      bus_.emit(ev::RouteWaypointSkipped{sessionId_, static_cast<std::int64_t>(waypoint_), 0});
      waypoint_ = (waypoint_ + 1) % c_.waypoints.size();
      bestWaypointDist_ = 1e9;
      waypointProgressMs_ = clock_.monoMs();
    }
    return;
  }
  // Waypoints carry no height: walk at the character's current height, as the Client does.
  const platform::Vec3 wp{c_.waypoints[waypoint_].x, host.position.y, c_.waypoints[waypoint_].z};
  double d = distance2d(host.position, wp);
  auto now = clock_.monoMs();
  if (d <= c_.waypointReachedM) {
    bus_.emit(ev::RouteWaypointReached{sessionId_, static_cast<std::int64_t>(waypoint_)});
  } else {
    if (d < bestWaypointDist_ - 1.0) {
      bestWaypointDist_ = d;
      waypointProgressMs_ = now;
    }
    if (now - waypointProgressMs_ < c_.waypointStuckMs) {
      sendMove(wp, false);
      return;
    }
    bus_.emit(ev::RouteWaypointSkipped{sessionId_, static_cast<std::int64_t>(waypoint_), (now - waypointProgressMs_) / 1000});
  }
  waypoint_ = (waypoint_ + 1) % c_.waypoints.size();
  bestWaypointDist_ = 1e9;
  waypointProgressMs_ = now;
  if (c_.nav && c_.flyMinM > 0) return;  // the next tick flies there (or walks, when close)
  sendMove({c_.waypoints[waypoint_].x, host.position.y, c_.waypoints[waypoint_].z}, true);
}

// ---------------------------------------------------------------- flight

bool GatheringEngine::flyLeg(const game::HostState& host, double x, double z, bool& failed) {
  failed = false;
  if (!c_.nav || c_.flyMinM <= 0) return false;
  auto& nav = *c_.nav;
  if (navUsed_ && (std::fabs(flyX_ - x) > 0.5 || std::fabs(flyZ_ - z) > 0.5)) cancelFlight(!c_.stayAirborne);
  if (!navUsed_) {
    if (std::hypot(double(host.position.x) - x, double(host.position.z) - z) <= (hide_ ? 10 : c_.flyMinM) &&
        !mustRise(host.position, {x, z}))
      return false;
    if (clock_.monoMs() < noFlyUntilMs_) return false;
    // Still coming down from a cancelled flight (a new target mid-air): a takeoff now is refused.
    if (motion_ && motion_->env == 2 && !c_.stayAirborne) return true;
    // Round the avoid zones along the drawn trails; straight when clear.
    airPath_ = course({host.position.x, host.position.z}, {x, z});
    airLeg_ = 0;
    flyX_ = x;
    flyZ_ = z;
    startLeg(host);
    navUsed_ = true;
  }
  auto st = nav.tick({host.position, motion_});
  if (st == Navigator::Status::Arrived && airLeg_ + 1 < airPath_.size()) {  // a trail point: on to the next
    ++airLeg_;
    startLeg(host);
    return true;
  }
  // The flight failed and the Navigator fell back to walking: the Route walks itself instead
  // (its own unreachable checks, and an attack can still be evaded).
  if (st == Navigator::Status::Moving && !nav.flying() && !(motion_ && motion_->env == 2)) {
    nav.cancel();
    navUsed_ = false;
    noFlyUntilMs_ = clock_.monoMs() + c_.flyRetryMs;  // walk a while, then try the air again
    return false;
  }
  if (st == Navigator::Status::Moving) return true;
  navUsed_ = false;
  auto now = clock_.monoMs();
  // On the ground again: the walking timers start from here, not from the plan.
  planMs_ = now;
  planProgressMs_ = now;
  bestPlanDist_ = 1e9;
  lastMoveMs_ = 0;
  if (st == Navigator::Status::Arrived) return false;
  nav.cancel();  // Failed, or Advising (no AI on the Route): give the Mine up
  failed = true;
  return true;
}

void GatheringEngine::startLeg(const game::HostState& host) {
  auto p = airPath_[airLeg_];
  bool last = airLeg_ + 1 >= airPath_.size();
  // Staying up: stop the cruise where the Mine is in reach of a gather order (it comes down by itself).
  // A trail point is only passed by: a loose arrival, never a landing.
  double arrive = !last ? 20.0 : hide_ ? 8.0 : c_.stayAirborne ? c_.approachStartM * 0.8 : c_.flyArriveM;
  // Staying up: cruise at a height over the ground, not over the last leg's height (it ratcheted up
  // to 650 m, 2026-12-21), so each Mine is a short way down.
  double cruise = c_.stayAirborne || !last ? cruiseY({host.position.x, host.position.z}, host.position.y, p) : 0;
  c_.nav->go(static_cast<float>(p.x), static_cast<float>(p.z), "route", host.position, true, arrive, cruise, 0,
             last && !c_.stayAirborne);
  if (lowFlight())
    c_.nav->setRamp(
        climbRamp(c_.ground, host.position, {p.x, p.z}, cruise, c_.rampMarginM, c_.descentNearM, hitWithin(c_.calmMs)));
}

AtMine GatheringEngine::lookAtMine(const Target& t) const {
  AtMine s;
  s.attacked = !guards_.attackers({t.mine.position.x, t.mine.position.z}, clock_.monoMs()).empty();
  if (s.attacked) s.attackers = attackersKind(t, 0);
  return s;
}

bool GatheringEngine::leaveMine(const game::HostState& host, const std::vector<game::Mine>& mines) {
  if (!target_) return false;
  auto& t = *target_;
  bool cancelled = t.seenGather && cancelledByHit(t);
  if (cancelled) judgeHit(true);
  // Just ended with no hit: the Mine is about to vanish, ours.
  if (t.seenGather && !cancelled) return false;
  AtMine s = c_.watchMonsters ? lookAtMine(t) : AtMine{};
  s.cancelled = cancelled;
  MapCandidate m{static_cast<int>(t.mine.position.x), static_cast<int>(t.mine.position.z), t.mine.tid, t.mine.info, 0};
  s.playerHasIt = rivalAt(host, mines, m, !cancelled).has_value();
  switch (decideAtMine(s)) {
    case MineAction::LeaveToPlayer:
      yieldMine(host, mines, m, !cancelled);
      skipUntil_[t.mine.id] = clock_.monoMs() + c_.goneHoldMs;
      exec_.stop();  // or it goes on down and begins the gather there
      loseTarget("rival");
      return true;
    case MineAction::GiveUp:
      if (!c_.nav || c_.evadeHoverMs <= 0) return false;
      evade(host, lastHp_.value_or(0), cancelled ? t.hitLost : 0, cancelled ? "cancelled" : "targeted");
      return true;
    default: return false;
  }
}

double GatheringEngine::nextMineSeconds(const game::HostState& host) const {
  if (!list_) return kNoMineS;
  auto held = heldFrom(*list_);
  if (target_ && target_->key) held.insert(*target_->key);
  for (const auto& m : *list_)  // the monsters here cover the Mines close by too
    if (Point2 at{static_cast<double>(m.x), static_cast<double>(m.z)};
        !guards_.attackers(at, clock_.monoMs(), kAttackerMs).empty())
      held.insert(keyOf(m));
  auto p = planNext(planner_, {host.position.x, host.position.z}, *list_, held);
  return p && p->available ? p->seconds : kNoMineS;
}

MobBook::Kind GatheringEngine::attackersKind(const Target& t, std::int64_t withinMs) const {
  using Kind = MobBook::Kind;
  auto all = guards_.attackers({t.mine.position.x, t.mine.position.z}, clock_.monoMs(), withinMs);
  bool unknown = all.empty();
  for (const auto& a : all) {
    auto k = book_->kind(a.tid);
    if (k == Kind::Cancels) return k;
    unknown |= k == Kind::Unknown;
  }
  return unknown ? Kind::Unknown : Kind::Harmless;
}

void GatheringEngine::judgeHit(bool cancelled) {
  if (!c_.watchMonsters || !target_ || target_->hitJudged) return;
  target_->hitJudged = true;
  auto all = guards_.attackers({target_->mine.position.x, target_->mine.position.z}, clock_.monoMs(), kAttackerMs);
  if (all.empty()) return;
  const auto& a = all.front();
  if (all.size() == 1)  // with more, whose hit it was cannot be told
    book_->hit(a.tid, {target_->hitLost, cancelled, a.distanceM, a.home != Guards::Home::Unknown, a.home == Guards::Home::Near});
  bus_.emit(ev::RouteMobHit{a.tid, target_->hitLost, cancelled, round1(a.distanceM), Guards::homeName(a.home),
                            static_cast<std::int64_t>(all.size()), MobBook::kindName(book_->kind(a.tid))});
}

void GatheringEngine::giveUpMine() {
  evades_ = 0;
  if (c_.watchMonsters && target_ && target_->key) book_->visited(*target_->key, true);
  std::uint32_t mineId = target_ ? target_->mine.id : 0;
  std::optional<MapKey> key = target_ && target_->key ? target_->key : plan_ ? std::optional(keyOf(plan_->mine)) : std::nullopt;
  if (target_)
    fail("attacked", false);
  else
    afterAttempt();
  if (key) exclude(*key, c_.attackedHoldMs);
  if (mineId) skipUntil_[mineId] = clock_.monoMs() + c_.attackedHoldMs;  // the patrol knows no map entries
}

void GatheringEngine::evade(const game::HostState& host, int hp, int lost, const char* reason) {
  ++evades_;
  std::uint32_t tid = target_ ? target_->mine.tid : plan_ ? plan_->mine.tid : 0;
  const game::MineInfo* info = target_ ? target_->mine.info : plan_ ? plan_->mine.info : nullptr;
  auto home =
      target_ ? guards_.home({target_->mine.position.x, target_->mine.position.z}, clock_.monoMs()) : Guards::Home::Unknown;
  double nextS = c_.watchMonsters ? nextMineSeconds(host) : 0;
  bool back = !c_.watchMonsters && evades_ <= c_.evadeMax;
  if (c_.watchMonsters) lastHitMs_ = clock_.monoMs();  // it has us as target: high up and no descent for a moment
  bus_.emit(ev::RouteEvade{sessionId_, tid, nameOf(info), hp, lost, evades_, reason, Guards::homeName(home), back,
                           round1(std::min(nextS, 999.0))});
  if (!back) {  // this Mine is guarded: leave it to its monsters for a while
    giveUpMine();
    bool elsewhere = !c_.watchMonsters || nextS < kNoMineS;  // nowhere to fly to: up over the spot, then
    if ((c_.evadeMax == 0 || c_.watchMonsters) &&
        elsewhere) {  // no hover over the spot: the flight to the next Mine climbs away from here
      exec_.stop();
      if (navUsed_) cancelFlight(false);
      return;
    }
  }
  riseHere(host);
}

void GatheringEngine::riseHere(const game::HostState& host) {
  evadeFrom_ = phase_;
  exec_.stop();
  // Straight up over the spot: the cruise is already "arrived", so it hovers, then lands here.
  // Up to the usual cruise height over the ground, never "60 m above wherever it is" (it ratcheted up).
  double cruise = c_.stayAirborne ? cruiseBaseY(host.position.y) + c_.flyAltitudeM : 0;
  c_.nav->go(host.position.x, host.position.z, "route_evade", host.position, true, 1e6, cruise, c_.evadeHoverMs,
             !c_.stayAirborne);
  navUsed_ = true;
  flyX_ = host.position.x;
  flyZ_ = host.position.z;
  phase_ = Phase::Evading;
}

bool GatheringEngine::tooHurtToDescend() {
  if (!target_ || !c_.watchMonsters || !recovering_) return false;
  bus_.emit(ev::RouteEvade{sessionId_, target_->mine.tid, nameOf(target_->mine.info), lastHp_.value_or(0), 0, evades_, "low_hp",
                           Guards::homeName(Guards::Home::Unknown), false, 0.0});
  phase_ = idlePhase();
  giveUpMine();
  return true;
}

bool GatheringEngine::heldByGather(const game::ActionState& action) {
  constexpr std::int64_t kAgainMs = 500, kWaitMs = 1500, kLingersMs = 1500;
  auto now = clock_.monoMs();
  bool ours = target_ && (phase_ == Phase::Approaching || phase_ == Phase::Gathering);
  bool finishing = now - gatheredMs_ < kLingersMs;  // the bar of the Mine just gathered
  if (ours || finishing || action.kind != game::ActionKind::Gathering) {
    heldMs_ = 0;
    return false;
  }
  if (!heldMs_) heldMs_ = now;
  if (now - letGoMs_ >= kAgainMs) {
    letGoMs_ = now;
    exec_.cancelGather();
  }
  return now - heldMs_ < kWaitMs;
}

void GatheringEngine::watchStuck(const platform::Vec3& at) {
  constexpr std::int64_t kStuckMs = 30'000, kRelogEveryMs = 600'000, kLongestTickMs = 1000;
  constexpr double kMovedM = 3;
  auto now = clock_.monoMs();
  auto passed = std::min(now - stuckTickMs_, kLongestTickMs);
  stuckTickMs_ = now;
  bool moved = distance2d(at, stuckAt_) > kMovedM || std::fabs(at.y - stuckAt_.y) > kMovedM;
  bool held = heldMs_ != 0;
  bool onItsWay = navUsed_ && (phase_ == Phase::Traveling || phase_ == Phase::Hiding || phase_ == Phase::Evading);
  bool still = phase_ == Phase::Planning || phase_ == Phase::Traveling;  // a flight that failed, about to start again
  if (moved || !(held || onItsWay || still) || (recovering_ && !held)) {
    stuckAt_ = at;
    stuckForMs_ = 0;
    return;
  }
  if (held || onItsWay) stuckForMs_ += passed;
  auto limit = kStuckMs + (phase_ == Phase::Evading && !held ? c_.evadeHoverMs : 0);
  if (stuckForMs_ < limit || now - relogMs_ < kRelogEveryMs) return;
  relogMs_ = now;
  relog_ = true;
  bus_.emit(ev::RouteStuck{sessionId_, round1(at.x), round1(at.z), stuckForMs_ / 1000, held, phaseName(phase_)});
  stuckForMs_ = 0;
}

void GatheringEngine::evading(const game::HostState& host) {
  auto st = c_.nav->tick({host.position, motion_});
  if (st == Navigator::Status::Moving) return;
  navUsed_ = false;
  if (st != Navigator::Status::Arrived) c_.nav->cancel();  // refused takeoff: carry on as before
  auto now = clock_.monoMs();
  planMs_ = planProgressMs_ = now;
  bestPlanDist_ = 1e9;
  lastMoveMs_ = 0;
  if (tooHurtToDescend()) return;
  if (target_) {  // back to the same Mine, as after a Challenge
    target_->again(now);
    phase_ = Phase::Approaching;
  } else {
    phase_ = plan_ ? evadeFrom_ : idlePhase();
  }
}

void GatheringEngine::cancelFlight(bool land) {
  if (!navUsed_ || !c_.nav) return;
  navUsed_ = false;
  c_.nav->cancel(land);
}

// ---------------------------------------------------------------- Gathering

void GatheringEngine::sendMove(const platform::Vec3& to, bool force) {
  auto now = clock_.monoMs();
  bool sameTarget = std::fabs(to.x - lastMoveTo_.x) < 0.5f && std::fabs(to.z - lastMoveTo_.z) < 0.5f;
  if (!force && sameTarget && now - lastMoveMs_ < c_.reissueMs) return;
  exec_.moveTo(to);
  lastMoveMs_ = now;
  lastMoveTo_ = to;
}

double GatheringEngine::cruiseBaseY(double fromY) const {
  // The ground height the Client reports stays stale while flying (stuck at a hill's 367 m for every
  // leg, 2026-12-21), so the base is the last Mine's height: Mines sit on the ground of the Area.
  if (lastMineY_ > 0) return lastMineY_;
  if (motion_ && motion_->groundHeight > 0 && motion_->env != 2) return motion_->groundHeight;
  return fromY;
}

double GatheringEngine::cruiseY(Point2 from, double fromY, const AirPoint& to) const {
  if (to.alt > 0) return cruiseBaseY(fromY) + to.alt;  // a height drawn on the Route UI
  if (c_.flyClearanceM > 0)
    if (auto top = highestGround(c_.ground, from, {to.x, to.z}))
      return *top + (!running() && (hitWithin(c_.highAfterHitMs) || recovering_) ? std::max(c_.flyClearanceM, c_.flyAltitudeM)
                                                                                 : c_.flyClearanceM);
  return cruiseBaseY(fromY) + c_.flyAltitudeM;
}

// In flight, with the Mine in sight and a clear line down to it: the gather order now, from here.
bool GatheringEngine::descendToMine(const game::HostState& host, const std::vector<game::Mine>& mines, const MapCandidate& m) {
  if (!lowFlight() || stayUp() || !navUsed_ || !motion_ || motion_->env != 2) return false;
  const auto* obj = matchObject(mines, m);
  if (!obj || distance2d(host.position, obj->position) > c_.descentRangeM) return false;
  if (!descentClear(c_.ground, host.position, obj->position, c_.descentMarginM, c_.descentNearM)) return false;
  cancelFlight(false);
  beginGathering(host, *obj, keyOf(m));
  return true;
}

void GatheringEngine::beginGathering(const game::HostState& host, const game::Mine& mine, std::optional<MapKey> key) {
  if (mine.position.y > 0) lastMineY_ = mine.position.y;
  target_ = Target{mine, key, "G" + std::to_string(clock_.epochMs()) + "-" + std::to_string(++attemptSeq_), clock_.monoMs()};
  phase_ = Phase::Approaching;
  bus_.emit(ev::GatheringStarted{target_->attemptId, sessionId_, mine.id, mine.tid, nameOf(mine.info),
                                 std::string(game::categoryName(mine.info->category)),
                                 round1(distance2d(host.position, mine.position))});
  lastMoveMs_ = 0;
}

void GatheringEngine::approach(const game::HostState& host, const std::vector<game::Mine>& mines,
                               const game::ActionState& action) {
  if (!target_) return;
  auto& t = *target_;
  double d = distance2d(host.position, t.mine.position);
  auto now = clock_.monoMs();
  if (action.kind == game::ActionKind::Gathering && d <= c_.vanishRangeM) {  // it went on through a pause
    phase_ = Phase::Gathering;
    return;
  }
  if (!findById(mines, t.mine.id)) {
    if (minesKnown_ || now - t.startedMs > c_.approachTimeoutMs) fail("vanished_before_gather", false);
    return;
  }
  if (tooHurtToDescend() || leaveMine(host, mines)) return;
  if (c_.stayAirborne && motion_ && motion_->env == 2) {  // the gather order flies it down to the Mine
    exec_.gather(t.mine.id);
    t.gatherSentMs = now;
    t.gatherSends = 1;
    phase_ = Phase::Gathering;
    return;
  }
  if (d <= c_.gatherRangeM) {
    exec_.gather(t.mine.id);
    t.gatherSentMs = now;
    t.gatherSends = 1;
    phase_ = Phase::Gathering;
    return;
  }
  if (now - t.startedMs > c_.approachTimeoutMs) {
    fail("approach_timeout", true);
    return;
  }
  sendMove(t.mine.position, false);
}

void GatheringEngine::gather(const game::HostState& host, const std::vector<game::Mine>& mines, const game::ActionState& action) {
  if (!target_) return;
  auto& t = *target_;
  auto now = clock_.monoMs();
  bool gathering = action.kind == game::ActionKind::Gathering;
  if (gathering) {
    t.seenGather = true;
    t.actionEndMs = 0;
  } else if (t.seenGather && !t.actionEndMs) {
    t.actionEndMs = now;
  }
  bool present = findById(mines, t.mine.id) != nullptr;
  double d = distance2d(host.position, t.mine.position);
  // Facts first: the Mine is gone -> done (ours if we were gathering next to it), never a clock.
  if (!present && !minesKnown_) {  // cannot tell; too long like this and the try ends, credited to nobody
    if (now - t.startedMs > c_.gatherCapMs) fail("gather_timeout", false);
    return;
  }
  if (!present) {
    if (t.seenGather && d <= c_.vanishRangeM)
      succeed();
    else
      loseTarget(t.seenGather ? "vanished_far" : "vanished_without_gather");
    return;
  }
  if (now - t.startedMs > c_.gatherCapMs) {
    fail("gather_timeout", true);
    return;
  }
  if (gathering) {  // the bar is running
    if (t.hitMs && now - t.hitMs > c_.cancelWindowMs) judgeHit(false);
    return;
  }
  if (leaveMine(host, mines)) return;
  if (t.seenGather) {
    // It stopped with the Mine still there (a hit, a stray input): order it again.
    if (now - t.actionEndMs < c_.gatherSettleMs) return;  // the Mine can vanish a moment after
    if (++t.resumes > c_.gatherMaxResumes) {
      fail("interrupted", true);
      return;
    }
    exec_.gather(t.mine.id);
    t.gatherSentMs = now;
    t.seenGather = false;
    t.actionEndMs = 0;
    t.bestDist = 1e9;
    t.progressMs = now;
    return;
  }
  // Not gathering yet: while it keeps coming closer (down from the air, or walking), wait.
  double d3 = std::hypot(d, double(host.position.y) - t.mine.position.y);
  if (!t.progressMs) t.progressMs = now;
  if (d3 < t.bestDist - 0.3) {
    t.bestDist = d3;
    t.progressMs = now;
    return;
  }
  if (now - t.progressMs < c_.gatherStallMs) return;
  // Stalled short of it: order again (the Client walks or flies it down to the Mine).
  bool fromAir = motion_ && motion_->env == 2;
  if (d > c_.gatherRangeM && !fromAir && !c_.stayAirborne) {
    phase_ = Phase::Approaching;  // drifted away on foot: walk back
    return;
  }
  if (t.gatherSends >= c_.gatherMaxSends) {
    fail("no_gather_action", true);
    return;
  }
  exec_.gather(t.mine.id);
  t.gatherSentMs = now;
  ++t.gatherSends;
  t.progressMs = now;
}

void GatheringEngine::succeed() {
  if (!target_) return;
  auto& t = *target_;
  judgeHit(false);
  gatheredMs_ = clock_.monoMs();
  if (c_.watchMonsters && t.key) book_->visited(*t.key, false);
  ++sessionGathered_;
  ++totalGathered_;
  failures_.erase(t.mine.id);
  if (t.key) {
    turnedBack_.erase(*t.key);
    gatheredAt_[*t.key] = clock_.monoMs();
    exclude(*t.key, c_.goneHoldMs);  // until the next list shows its respawn deadline
  }
  bus_.emit(ev::GatheringGathered{t.attemptId, t.mine.id, t.mine.tid, nameOf(t.mine.info),
                                  std::string(game::categoryName(t.mine.info->category)), clock_.monoMs() - t.startedMs});
  afterAttempt();
}

void GatheringEngine::fail(const std::string& reason, bool countAgainstMine) {
  if (!target_) return;
  auto& t = *target_;
  int failures = 0;
  if (countAgainstMine) {
    failures = ++failures_[t.mine.id];
    if (failures >= c_.failuresToSkipMine) {
      skipUntil_[t.mine.id] = clock_.monoMs() + c_.skipMineMs;
      if (t.key) exclude(*t.key, c_.skipMineMs);
      failures_.erase(t.mine.id);
    }
    ++sessionFailed_;
    ++totalFailed_;
  }
  if (t.key && !countAgainstMine) exclude(*t.key, c_.goneHoldMs);
  bus_.emit(ev::GatheringFailed{t.attemptId, t.mine.id, t.mine.tid, nameOf(t.mine.info), reason, failures});
  afterAttempt();
}

void GatheringEngine::afterAttempt() {
  if (phase_ != Phase::Evading) evades_ = 0;
  target_.reset();
  plan_.reset();
  phase_ = idlePhase();
  lastMoveMs_ = 0;
  waypointProgressMs_ = clock_.monoMs();
  bestWaypointDist_ = 1e9;
}

nlohmann::json GatheringEngine::status() const {
  nlohmann::json j = {{"phase", phaseName(phase_)},
                      {"session_id", sessionId_},
                      {"patrol", patrolMode_},
                      {"session_gathered", sessionGathered_},
                      {"session_failed", sessionFailed_},
                      {"gathered", totalGathered_},
                      {"failed", totalFailed_},
                      {"excluded", excluded().size()},
                      {"hostiles", hostiles_.count(clock_.monoMs())},
                      {"dangers", planner_.dangers.size()},
                      {"waypoint", waypoint_}};
  if (navUsed_ && airPath_.size() > 1) {  // a flight round an avoid zone: the trail points still ahead
    auto rest = nlohmann::json::array();
    for (std::size_t i = airLeg_; i < airPath_.size(); ++i) rest.push_back({airPath_[i].x, airPath_[i].z, airPath_[i].alt});
    j["air_path"] = std::move(rest);
  }
  if (hide_)
    j["hide"] = {{"from", hide_->from},
                 {"x", hide_->at.x},
                 {"z", hide_->at.z},
                 {"there", hide_->arrivedMs != 0},
                 {"for_s", (clock_.monoMs() - hide_->startMs) / 1000}};
  if (plan_)
    j["plan"] = {{"tid", plan_->mine.tid},
                 {"name", nameOf(plan_->mine.info)},
                 {"x", plan_->mine.x},
                 {"z", plan_->mine.z},
                 {"available", plan_->available},
                 {"remaining_s", plan_->available ? 0 : plan_->mine.remainingMs / 1000}};
  if (target_)
    j["target"] = {{"mine_id", target_->mine.id},
                   {"tid", target_->mine.tid},
                   {"name", nameOf(target_->mine.info)},
                   {"seen_gather", target_->seenGather}};
  return j;
}

}  // namespace tcg::features
