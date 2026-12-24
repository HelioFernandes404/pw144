#include "features/farm.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

FarmEngine::FarmEngine(FarmConfig config, std::unordered_map<std::uint32_t, game::MonsterTemplate> templates, Navigator& nav,
                       ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
    : c_(std::move(config)),
      templates_(std::move(templates)),
      nav_(nav),
      exec_(executor),
      bus_(bus),
      clock_(clock),
      rotation_(c_, executor, clock),
      survival_(c_, executor, bus, clock),
      looter_(c_, executor, bus, clock),
      area_(c_, bus, clock),
      patrol_(PatrolConfig{.waitMs = c_.patrolWaitMs}),
      points_(c_, executor, bus, clock),
      escape_(c_, executor, clock) {}

const char* FarmEngine::phaseName(Phase p) {
  switch (p) {
    case Phase::Stopped: return "stopped";
    case Phase::Paused: return "paused";
    case Phase::Seeking: return "seeking";
    case Phase::Fighting: return "fighting";
    case Phase::Resting: return "resting";
    case Phase::Returning: return "returning";
    case Phase::Looting: return "looting";
    case Phase::Fleeing: return "fleeing";
    case Phase::Dead: return "dead";
  }
  return "?";
}

void FarmEngine::start(int level) {
  if (phase_ != Phase::Stopped) return;
  phase_ = Phase::Seeking;
  paused_ = false;
  recallHoldUntilMs_ = 0;
  startedMs_ = clock_.monoMs();
  kills_ = expTotal_ = 0;
  lastLevel_ = level;
  target_ = 0;
  skipUntil_.clear();
  looter_.reset();
  area_.reset();
  deathsInRow_ = killsSinceDeath_ = 0;
  penaltyUntilMs_ = 0;
  bus_.emit(ev::FarmStarted{area_.x(), area_.z(), area_.radiusM(), level});
}

void FarmEngine::stop(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  target_ = 0;
  // Only our own trip: the quest engine may already be walking with the same Navigator.
  if (navUsed_ && nav_.purpose() == "farm") nav_.cancel();
  navUsed_ = navSwitched_ = false;
  navRetryAtMs_ = 0;
  bus_.emit(ev::FarmStopped{reason, kills_, expTotal_, (clock_.monoMs() - startedMs_) / 1000});
}

void FarmEngine::setPaused(bool paused) { paused_ = paused; }

void FarmEngine::setGround(double x, double z) {
  if (phase_ == Phase::Stopped) area_.moveTo(x, z);
}

void FarmEngine::setTargets(std::set<std::uint32_t> tids) {
  if (phase_ == Phase::Stopped) onlyTids_ = std::move(tids);
}

void FarmEngine::setPatrol(const std::vector<Patrol::Stop>& stops, double rangeM) {
  if (phase_ != Phase::Stopped) return;
  patrol_.set(stops, onlyTids_);
  patrolRangeM_ = rangeM;
}

bool FarmEngine::jumping() const {
  auto now = clock_.monoMs();
  return phase_ == Phase::Dead || now < recallHoldUntilMs_ || now - revivedMs_ < c_.jumpGraceMs;
}

std::string FarmEngine::nameOf(std::uint32_t tid) const {
  auto it = templates_.find(tid);
  return it == templates_.end() ? std::string() : it->second.name;
}

int FarmEngine::levelBand() const { return c_.maxLevelAbove - (clock_.monoMs() < penaltyUntilMs_ ? 1 : 0); }

// ---------------------------------------------------------------- the tick

void FarmEngine::tick(const FarmView& v) {
  if (phase_ == Phase::Stopped || paused_) return;
  if (!v.host || !v.character || !v.vitals || !v.monsters) return;
  const auto& me = *v.character;
  amulet_ = v.hpAmulet;
  if (handleDeath(*v.vitals, me)) return;
  if (lastLevel_ && me.level > lastLevel_) bus_.emit(ev::FarmLevelUp{me.level});
  lastLevel_ = me.level;
  points_.spend(me);
  survival_.drink(v, phase_ == Phase::Fighting);
  area_.watchCrowd(v);
  if (landing(v)) return;
  auto on = attackers(v, me);
  if (fleeing(v, on)) return;
  if (clock_.monoMs() < recallHoldUntilMs_) return;  // Portal da Cidade is casting
  switch (phase_) {
    case Phase::Fighting: return fight(v, me, on.count);
    case Phase::Resting: return rest(v, me, on);
    case Phase::Returning:
      if (on.nearest) return engage(*on.nearest, me, *v.host, true);
      if (patrol_.on()) return patrol(v, me);
      return goBack(v, me);
    case Phase::Looting:
      if (on.nearest) return engage(*on.nearest, me, *v.host, true);
      if (looter_.tick(v)) phase_ = Phase::Seeking;
      return;
    case Phase::Seeking: return seek(v, me, on);
    default: return;
  }
}

bool FarmEngine::handleDeath(const game::Vitals& vit, const game::Character& me) {
  if (!vit.dead && phase_ != Phase::Dead) return false;
  if (!vit.dead) {  // revived
    revivedMs_ = clock_.monoMs();
    penaltyUntilMs_ = revivedMs_ + c_.deathPenaltyMs;
    bus_.emit(ev::FarmRecovered{vit.hp, c_.maxLevelAbove - 1, c_.deathPenaltyMs / 1000});
    startRest(vit);
  } else if (phase_ != Phase::Dead) {
    if (killsSinceDeath_ >= c_.killsToClearDeaths) deathsInRow_ = 0;
    ++deathsInRow_;
    killsSinceDeath_ = 0;
    target_ = 0;
    if (patrol_.on()) endTrip();
    phase_ = Phase::Dead;
    bus_.emit(ev::FarmDied{deathsInRow_, me.level});
    if (deathsInRow_ >= c_.maxDeathsInRow) stop("died_" + std::to_string(deathsInRow_) + "_in_a_row");
  }
  return true;  // HostMonitor revives in town
}

// Skills and attacks are refused in the air ("status atual"): outside a flight of the Navigator's
// own, land first and fight on the ground.
bool FarmEngine::landing(const FarmView& v) {
  if (!v.motion || v.motion->env != 2 || nav_.flying()) return false;
  if (auto now = clock_.monoMs(); now - lastLandMs_ >= c_.landRetryMs) {
    lastLandMs_ = now;
    exec_.stop();
    exec_.land();
  }
  return true;
}

FarmEngine::Attackers FarmEngine::attackers(const FarmView& v, const game::Character& me) const {
  Attackers out;
  if (!v.monsters || !v.host) return out;
  double nearestD = 1e9;
  for (const auto& m : *v.monsters) {
    if (ignored(m.tid) || m.target != me.id || (m.maxHp > 0 && m.hp <= 0) || corpse(m.id)) continue;
    ++out.count;
    out.centre.x += m.position.x;
    out.centre.z += m.position.z;
    if (skipped(m.id)) continue;
    if (double d = game::distance2d(m.position, v.host->position); d < nearestD) out.nearest = &m, nearestD = d;
  }
  if (out.count) {
    out.centre.x /= static_cast<float>(out.count);
    out.centre.z /= static_cast<float>(out.count);
  }
  return out;
}

bool FarmEngine::fleeing(const FarmView& v, const Attackers& on) {
  if (!v.vitals) return false;
  if (phase_ == Phase::Fleeing) {
    if (survival_.flee(*v.vitals, on.count)) startRest(*v.vitals);
    return true;
  }
  if (!survival_.mustFlee(v, on.count)) return false;
  target_ = 0;
  if (patrol_.on()) endTrip();
  phase_ = Phase::Fleeing;
  survival_.startFlee(v, on.count, on.centre, {static_cast<float>(area_.x()), 0, static_cast<float>(area_.z())});
  return true;
}

// An HP amulet refills by itself: no meditation while one is worn (the user's rule, 2026-12-23).
void FarmEngine::startRest(const game::Vitals& vit) {
  phase_ = amulet_ ? Phase::Seeking : Phase::Resting;
  if (amulet_) return;
  survival_.startRest(vit);
}

void FarmEngine::rest(const FarmView& v, const game::Character& me, const Attackers& on) {
  if (!v.vitals || !v.host || !survival_.rest(*v.vitals, on.nearest != nullptr, amulet_)) return;
  phase_ = Phase::Seeking;
  if (on.nearest) engage(*on.nearest, me, *v.host, true);
}

void FarmEngine::recall() {
  exec_.castSkill(c_.recallSkill);
  recallHoldUntilMs_ = clock_.monoMs() + c_.recallHoldMs;  // any move cancels the cast
  bus_.emit(ev::FarmTargetSkipped{0, 0, "recall"});
}

void FarmEngine::seek(const FarmView& v, const game::Character& me, const Attackers& on) {
  if (!v.host || !v.vitals) return;
  const auto& here = v.host->position;
  switch (escape_.tick(here, on.nearest != nullptr)) {
    case Escape::Result::Walking: return;
    case Escape::Result::Trapped:
      // Walled in (a pit among rocks): no walk gets out. Back to town; never hunt near here again.
      area_.addTrap(here);
      return recall();
    case Escape::Result::None: break;
  }
  if (on.nearest) return engage(*on.nearest, me, *v.host, true);
  if (looter_.start(v)) {
    phase_ = Phase::Looting;
    return;
  }
  if (patrol_.on()) return patrol(v, me);
  if (!amulet_ && survival_.needsRest(*v.vitals)) return startRest(*v.vitals);
  if (!area_.contains(here) || (onlyTids_.empty() && area_.upgrade(here, me.level, levelBand()))) {
    phase_ = Phase::Returning;
    return;
  }
  if (rotation_.buff(v)) return;
  if (const auto* m = best(v, me)) engage(*m, me, *v.host, false);
}

// ---------------------------------------------------------------- the patrol

// Too hurt for a new fight.
bool FarmEngine::tired(const game::Vitals& vit) const { return !amulet_ && vit.hp * 100.0 < c_.patrolFightHpPct * vit.maxHp; }

// HP comes back while walking; it stands to rest only below the farm's own limit, when an aggressive
// monster could take the walk for an invitation, or with nowhere to walk to.
bool FarmEngine::mustRest(const FarmView& v) const {
  if (amulet_ || !v.vitals || !v.host) return false;
  if (survival_.needsRest(*v.vitals)) return true;
  if (!tired(*v.vitals)) return false;
  auto aggressive = [&](std::uint32_t tid) {
    auto t = templates_.find(tid);
    return t != templates_.end() && t->second.aggressive;
  };
  if (patrol_.stops().size() < 2 || std::any_of(onlyTids_.begin(), onlyTids_.end(), aggressive)) return true;
  return v.monsters && std::any_of(v.monsters->begin(), v.monsters->end(), [&](const auto& m) {
           return aggressive(m.tid) && game::distance2d(m.position, v.host->position) <= c_.patrolDangerM;
         });
}

// What a target costs, less is better: its distance, or in a public quest its HP per point as well.
double FarmEngine::cost(const FarmView& v, const game::Monster& m, double distanceM) const {
  auto p = worth_.find(m.tid);
  auto t = templates_.find(m.tid);
  if (!shared_ || p == worth_.end() || p->second <= 0 || t == templates_.end()) return distanceM;
  auto on = v.players ? std::count_if(v.players->begin(), v.players->end(), [&](const auto& o) { return o.target == m.id; }) : 0;
  return static_cast<double>(t->second.hp) / p->second * (1.0 + distanceM / c_.sharedWayM) *
         (1.0 + c_.sharedOtherCost * static_cast<double>(on));
}

// The nearest wanted monster the Client has loaded, wherever the walk is.
const game::Monster* FarmEngine::nearestWanted(const FarmView& v, const game::Character& me) const {
  if (!v.monsters || !v.host) return nullptr;
  const auto& here = v.host->position;
  const game::Monster* out = nullptr;
  double least = 0;
  for (const auto& m : *v.monsters) {
    if (!m.selectable || ignored(m.tid) || !onlyTids_.contains(m.tid) || skipped(m.id) || (m.maxHp > 0 && m.hp <= 0)) continue;
    if (!shared_ && someoneElses(v, m, me.id)) continue;  // someone else's fight
    double d = game::distance2d(m.position, here);
    if (d > patrolRangeM_ || area_.nearTrap(m.position)) continue;
    if (!shared_ && c_.reachable && !c_.reachable(here.x, here.z, m.position.x, m.position.z)) continue;
    if (double c = cost(v, m, d); !out || c < least) out = &m, least = c;
  }
  return out;
}

// Something bars the straight way to the target: the Navigator goes round it.
bool FarmEngine::detour(const game::Monster& m, const FarmView& v) {
  if (!v.host || !patrol_.on() || detour_ == m.id || clock_.monoMs() - lastProgressMs_ < c_.detourMs) return false;
  if (game::distance2d(m.position, v.host->position) <= c_.detourM || (!shared_ && m.maxHp > 0 && m.hp < m.maxHp)) return false;
  detour_ = m.id;
  target_ = 0;
  exec_.stop();
  approach(m, v);
  return true;
}

// Each tick, standing or walking: a wanted monster in sight is fought, else the next spawn.
void FarmEngine::patrol(const FarmView& v, const game::Character& me) {
  if (!v.host || !v.vitals) return;
  if (navUsed_ && nav_.flying()) return navigateBack(v, me);  // a flight ends with its landing
  if (mustRest(v)) {
    endTrip();
    return startRest(*v.vitals);
  }
  const auto* m = tired(*v.vitals) ? nullptr : nearestWanted(v, me);
  double reach = m && m->id == detour_ ? c_.detourM : c_.patrolEngageM;
  if (m && game::distance2d(m->position, v.host->position) <= reach) return engage(*m, me, *v.host, false);
  if (m) return approach(*m, v);
  auto now = clock_.monoMs();
  if (phase_ == Phase::Seeking && area_.contains(v.host->position)) {
    if (patrol_.empty(now)) toNextStop(v.host->position);
  } else if (patrol_.reached(v.host->position, {area_.x(), area_.z()}, now)) {
    endTrip();
    phase_ = Phase::Seeking;
  } else {
    phase_ = Phase::Returning;
    navigateBack(v, me);
  }
}

// Too far for the Client's own walk to a target: the Navigator goes there.
void FarmEngine::approach(const game::Monster& m, const FarmView& v) {
  if (!v.host) return;
  phase_ = Phase::Returning;
  patrol_.fighting();
  if (!navUsed_ || distanceTo(m.position, navX_, navZ_) > c_.patrolFollowM) {
    navUsed_ = true;
    navX_ = m.position.x;
    navZ_ = m.position.z;
    nav_.go(m.position.x, m.position.z, "farm", v.host->position);
  }
  auto st = nav_.tick({v.host->position, v.motion});
  if (st == Navigator::Status::Arrived) navUsed_ = false;
  if (st != Navigator::Status::Failed) return;
  endTrip();
  skip(m.id, m.tid, "unreachable", c_.unreachableSkipMs);
}

void FarmEngine::toNextStop(const platform::Vec3& here) {
  auto s = patrol_.next(here);
  if (!s) return;
  area_.moveTo(s->x, s->z);
  bus_.emit(ev::FarmPatrolStop{s->x, s->z, area_.distance(here), static_cast<int>(patrol_.stops().size())});
  phase_ = Phase::Returning;
}

void FarmEngine::endTrip() {
  if (navUsed_) nav_.cancel();
  navUsed_ = navSwitched_ = false;
}

// ---------------------------------------------------------------- the way back to the ground

void FarmEngine::goBack(const FarmView& v, const game::Character& me) {
  if (!v.host) return;
  // A flight of ours: let the Navigator finish it (straight to the ground, then land).
  if ((navUsed_ && nav_.flying()) || area_.distance(v.host->position) > area_.radiusM() * 0.5) return navigateBack(v, me);
  phase_ = Phase::Seeking;
  endTrip();
}

bool FarmEngine::farFromPatrol(const platform::Vec3& here) const {
  const auto& stops = patrol_.stops();
  return patrol_.on() &&
         std::none_of(stops.begin(), stops.end(), [&](const auto& s) { return distanceTo(here, s.x, s.z) <= c_.flyMinM; });
}

int FarmEngine::killsOf(std::uint32_t tid) const {
  auto it = killsByTid_.find(tid);
  return it == killsByTid_.end() ? 0 : it->second;
}

void FarmEngine::navigateBack(const FarmView& v, const game::Character& me) {
  if (!v.host) return;
  const auto& here = v.host->position;
  auto now = clock_.monoMs();
  if (now < navRetryAtMs_) return;   // a trip failed: stand a while (hazards learned, maybe a recall)
  bool mayMove = onlyTids_.empty();  // a quest's ground is not ours to change
  // The ground is on another island (e.g. the configured one): hunt at the nearest reachable one.
  if (!navUsed_ && mayMove && !area_.reachableFrom(here) && area_.switchNear(here, me.level, c_.groundMaxDistM)) return;
  bool fly = wings_ && (shared_ ? area_.distance(here) > c_.sharedFlyM : farFromPatrol(here));
  // Walking what should be flown (the flight item came late, or somebody took the controls): ask again.
  bool walksIt = shared_ && navUsed_ && fly && !nav_.flying() && (!navFly_ || now - navAskedMs_ >= c_.sharedFlyRetryMs);
  if (!navUsed_ || walksIt || navX_ != area_.x() || navZ_ != area_.z()) {
    navUsed_ = true;
    navFly_ = fly;
    navAskedMs_ = now;
    navX_ = area_.x();
    navZ_ = area_.z();
    nav_.go(static_cast<float>(navX_), static_cast<float>(navZ_), "farm", here, fly, 0, fly ? here.y + c_.flyHeightM : 0);
    if (fly) nav_.keepClear(c_.flyClearM), nav_.rideIfFaster();
  }
  auto st = nav_.tick({here, v.motion});
  if (st == Navigator::Status::Arrived) {
    navUsed_ = false;
    phase_ = Phase::Seeking;
  } else if (st == Navigator::Status::Failed) {
    navUsed_ = false;
    nav_.cancel();
    bus_.emit(ev::FarmTargetSkipped{0, 0, "nav_failed"});
    if (patrol_.stops().size() > 1) return toNextStop(here);  // that spawn is out of reach today
    if (!navSwitched_ && mayMove && area_.switchNear(here, me.level, c_.groundNearM))
      navSwitched_ = true;  // once: hunt somewhere reachable from here
    else
      navRetryAtMs_ = now + c_.navRetryMs;
  }
}

// ---------------------------------------------------------------- the fight

// What was just killed stays in the list for some seconds, still "attacking" us and with its HP unread:
// engaging it again wastes them under the other mobs' hits (live).
bool FarmEngine::corpse(std::uint32_t id) const { return id == corpse_ && clock_.monoMs() < corpseUntilMs_; }

bool FarmEngine::skipped(std::uint32_t id) const {
  if (corpse(id)) return true;
  auto it = skipUntil_.find(id);
  return it != skipUntil_.end() && it->second > clock_.monoMs();
}

void FarmEngine::skip(std::uint32_t id, std::uint32_t tid, const std::string& reason, std::int64_t forMs) {
  skipUntil_[id] = clock_.monoMs() + (forMs > 0 ? forMs : c_.skipMs);
  bus_.emit(ev::FarmTargetSkipped{id, tid, reason});
  if (id == target_) target_ = 0;
  phase_ = Phase::Seeking;
}

const game::Monster* FarmEngine::best(const FarmView& v, const game::Character& me) const {
  if (!v.monsters || !v.host) return nullptr;
  // Courtesy, except for a quest's monster: people camp its only spawn (its own fight is still respected).
  auto anothersSpot = [&](const game::Monster& m) {
    return onlyTids_.empty() && v.players && std::any_of(v.players->begin(), v.players->end(), [&](const auto& p) {
             return !isMate(v, p.id) && game::distance2d(p.position, m.position) < c_.playerAvoidM;
           });
  };
  const game::Monster* out = nullptr;
  double bestScore = 0;
  for (const auto& m : *v.monsters) {
    if (!m.selectable || ignored(m.tid) || skipped(m.id)) continue;
    if (!onlyTids_.empty() && !onlyTids_.contains(m.tid)) continue;
    if (m.maxHp > 0 && m.hp <= 0) continue;               // dead
    if (!shared_ && someoneElses(v, m, me.id)) continue;  // someone else's fight
    if (m.level > me.level + levelBand()) continue;
    if (!area_.contains(m.position) || area_.nearTrap(m.position) || anothersSpot(m)) continue;
    auto t = templates_.find(m.tid);
    if (t == templates_.end() || t->second.exp <= 0 || t->second.hp <= 0) continue;  // critters, unknown
    double d = game::distance2d(m.position, v.host->position);
    double score = (static_cast<double>(t->second.exp) / t->second.hp) / (1.0 + d / 30.0);
    if (!out || score > bestScore) out = &m, bestScore = score;
  }
  return out;
}

void FarmEngine::engage(const game::Monster& m, const game::Character& me, const game::HostState& host, bool defending) {
  auto now = clock_.monoMs();
  patrol_.fighting();
  if (patrol_.on() && !defending) patrol_.saw(m.tid, {m.position.x, m.position.z});
  if (patrol_.on()) endTrip();
  target_ = m.id;
  targetTid_ = m.tid;
  targetLevel_ = m.level;
  targetPos_ = m.position;
  lastTargetHp_ = 0;
  bestDist_ = game::distance2d(m.position, host.position);
  lastProgressMs_ = now;
  engagedMs_ = lastSelectMs_ = lastAttackMs_ = now;
  selects_ = 1;
  selectedOnce_ = false;
  expAtEngage_ = me.exp;
  exec_.selectTarget(m.id);
  exec_.normalAttack();
  phase_ = Phase::Fighting;
  bus_.emit(ev::FarmTargetChosen{m.id, m.tid, nameOf(m.tid), m.level, game::distance2d(m.position, host.position), defending});
}

void FarmEngine::killed(const game::Character& me) {
  int gain = std::max(0, me.exp - expAtEngage_);
  expTotal_ += gain;
  ++kills_;
  ++killsByTid_[targetTid_];
  unreachableRow_ = 0;
  if (++killsSinceDeath_ >= c_.killsToClearDeaths) deathsInRow_ = 0;
  bus_.emit(ev::FarmKill{targetTid_, nameOf(targetTid_), targetLevel_, gain, clock_.monoMs() - engagedMs_});
  looter_.killedAt(targetPos_);
  corpse_ = target_;
  corpseUntilMs_ = clock_.monoMs() + c_.corpseMs;
  target_ = 0;
  phase_ = Phase::Seeking;
}

// Whether the target is selected; selects it again when it is not (false: this tick is spent on it).
bool FarmEngine::selected(const game::Monster& m, const game::Character& me) {
  auto now = clock_.monoMs();
  if (me.selectedTarget == target_) return selectedOnce_ = true;
  if (now - lastSelectMs_ < c_.selectTimeoutMs) return true;
  // The Client refuses while the mob's unselectable bit is on (it toggles): wait for it, up to the
  // fight timeout, without spending attempts.
  if (!m.selectable) return false;
  if (selects_ >= c_.selectAttempts) {
    skip(target_, targetTid_, selectedOnce_ ? "lost" : "select_refused");
    return false;
  }
  ++selects_;
  lastSelectMs_ = lastAttackMs_ = now;
  exec_.selectTarget(target_);
  exec_.normalAttack();
  return false;
}

// Stuck (behind a wall, unreachable spot): no damage dealt and not getting closer.
bool FarmEngine::unreachable(const game::Monster& m, const platform::Vec3& here) {
  auto now = clock_.monoMs();
  double d = game::distance2d(m.position, here);
  bool damaged = m.maxHp > 0 && lastTargetHp_ > 0 && m.hp < lastTargetHp_;
  if (m.maxHp > 0) lastTargetHp_ = m.hp;
  if (shared_ && d > c_.sharedReachM) damaged = false;  // the others' blows are no progress of ours
  if (damaged || d < bestDist_ - 1.0) lastProgressMs_ = now;
  bestDist_ = std::min(bestDist_, d);
  return now - lastProgressMs_ > c_.stuckMs;
}

void FarmEngine::fight(const FarmView& v, const game::Character& me, int attackers) {
  if (!v.monsters || !v.host) return;
  auto now = clock_.monoMs();
  const game::Monster* m = nullptr;
  for (const auto& x : *v.monsters)
    if (x.id == target_) m = &x;
  if (m) targetPos_ = m->position;
  // Death: the Client clears the selection and the mob's HP reads 0/0 again (the server only sends
  // HP for the selected target), so a cleared selection with an exp gain is a kill.
  bool died = !m || (m->maxHp > 0 && m->hp <= 0) || (selectedOnce_ && me.selectedTarget != target_ && me.exp > expAtEngage_);
  if (died) return selectedOnce_ ? killed(me) : skip(target_, targetTid_, "vanished");
  if (!selected(*m, me)) return;
  // Another player hit it first (it is not at full HP and fights someone else).
  if (!shared_ && someoneElses(v, *m, me.id) && m->maxHp > 0 && m->hp < m->maxHp) return skip(target_, targetTid_, "taken");
  if (!shared_ && now - engagedMs_ > c_.fightTimeoutMs) return skip(target_, targetTid_, "timeout");
  bool lost = unreachable(*m, v.host->position);
  if (!lost && detour(*m, v)) return;
  if (lost) {
    if (++unreachableRow_ >= c_.unreachableToEscape) {
      // Rocks, crystal spikes: every target is unreachable from here, so step out first.
      unreachableRow_ = 0;
      escape_.start(v.host->position);
      bus_.emit(ev::FarmTargetSkipped{target_, targetTid_, "escape"});
    }
    return skip(target_, targetTid_, "unreachable", c_.unreachableSkipMs);
  }
  if (me.selectedTarget != target_) return;
  if (m->maxHp > 0 && (rotation_.buff(v) || rotation_.guard(v, attackers) || rotation_.cast(v))) {
    lastAttackMs_ = now;
    return;
  }
  bool idle = v.action && v.action->kind == game::ActionKind::Idle;
  if (idle && now - lastAttackMs_ >= c_.attackReissueMs) {
    lastAttackMs_ = now;
    exec_.normalAttack();
  }
}

nlohmann::json FarmEngine::status() const {
  nlohmann::json j{{"phase", phaseName(phase_)},
                   {"paused", paused_},
                   {"kills", kills_},
                   {"looted", looter_.looted()},
                   {"players_near", area_.playersNear()},
                   {"exp", expTotal_},
                   {"ground", {{"x", area_.x()}, {"z", area_.z()}, {"radius_m", area_.radiusM()}}}};
  if (target_) j["target"] = {{"id", target_}, {"tid", targetTid_}, {"name", nameOf(targetTid_)}};
  return j;
}

}  // namespace tcg::features
