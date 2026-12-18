#include "features/gathering.h"

#include <cmath>

namespace tcg::features {

using game::distance2d;
namespace ev = tcg::events;

namespace {
double round1(double v) { return std::round(v * 10) / 10; }
std::string nameOf(const game::MineInfo* info) { return info ? std::string(info->name) : std::string("?"); }
}  // namespace

GatheringEngine::GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus,
                                 const platform::Clock& clock)
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {
  planner_.area = c_.area;
  planner_.categories = c_.categories;
  planner_.weights = c_.weights;
  planner_.mineTids = c_.mineTids;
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
  }
  return "?";
}

void GatheringEngine::start() {
  if (phase_ != Phase::Stopped) return;
  if (c_.area.size() < 3 && c_.waypoints.empty()) return;
  sessionId_ = "R" + platform::stampUtc(clock_.epochMs());
  sessionStartMs_ = clock_.monoMs();
  sessionGathered_ = sessionFailed_ = 0;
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
  exec_.stop();
  bus_.emit(ev::RouteSessionEnded{sessionId_, sessionGathered_, sessionFailed_, clock_.monoMs() - sessionStartMs_, reason});
}

void GatheringEngine::setPaused(bool paused) {
  if (phase_ == Phase::Stopped) return;
  if (paused && phase_ != Phase::Paused) {
    resumePhase_ = phase_;
    phase_ = Phase::Paused;
  } else if (!paused && phase_ == Phase::Paused) {
    // A Gathering interrupted by a Challenge restarts its approach; nothing is counted.
    if (target_) {
      target_->seenGather = false;
      target_->gatherSends = 0;
      target_->startedMs = clock_.monoMs();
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

const std::vector<game::Mine>* GatheringEngine::minesFor(const WorldView& view) {
  if (view.mines) {
    lastMines_ = *view.mines;
    lastMinesMs_ = clock_.monoMs();
    return &lastMines_;
  }
  // The table is rewritten while the server streams objects; tolerate short gaps.
  if (clock_.monoMs() - lastMinesMs_ <= 2000) return &lastMines_;
  return nullptr;
}

void GatheringEngine::tick(const WorldView& view) {
  if (phase_ == Phase::Stopped || phase_ == Phase::Paused) return;
  if (!view.host || !view.action) return;
  const auto* mines = minesFor(view);
  if (!mines) return;

  bool usable = view.mapList.has_value();
  if (usable == patrolMode_) {
    patrolMode_ = !usable;
    bus_.emit(ev::RouteFallback{sessionId_, patrolMode_, patrolMode_ ? "map list unavailable" : "map list back"});
    if (!target_) {
      plan_.reset();
      phase_ = idlePhase();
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
    case Phase::Approaching: approach(*view.host, *mines); break;
    case Phase::Gathering: gather(*view.host, *mines, *view.action); break;
    default: break;
  }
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
  auto p = planNext(planner_, {host.position.x, host.position.z}, list, excluded());
  if (!p) return;  // nothing in the Area yet: keep looking at the next list
  bool changed = !plan_ || keyOf(plan_->mine) != keyOf(p->mine) || plan_->available != p->available;
  plan_ = p;
  planMs_ = clock_.monoMs();
  arrivedMs_ = 0;
  bestPlanDist_ = 1e9;
  planProgressMs_ = planMs_;
  lastMoveMs_ = 0;
  phase_ = p->available ? Phase::Traveling : Phase::Waiting;
  if (changed)
    bus_.emit(ev::RouteTargetChosen{sessionId_, p->mine.tid, nameOf(p->mine.info), double(p->mine.x), double(p->mine.z),
                                    round1(p->distanceM), p->available ? 0 : (p->mine.remainingMs + 999) / 1000,
                                    p->availableCount});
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
  const auto& m = plan_->mine;
  auto key = keyOf(m);
  auto now = clock_.monoMs();
  // Someone else took it (the fresh list shows it respawning): choose again.
  if (const auto* e = findEntry(list, key); e && e->remainingMs > 0 && now - planMs_ > 1000) {
    bus_.emit(ev::RouteMineGone{sessionId_, m.tid, nameOf(m.info), double(m.x), double(m.z), "taken"});
    exclude(key, c_.goneHoldMs);
    phase_ = Phase::Planning;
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
      exclude(key, c_.goneHoldMs);
      phase_ = Phase::Planning;
    }
    return;
  }
  if (d < bestPlanDist_ - 1.0) {
    bestPlanDist_ = d;
    planProgressMs_ = now;
  }
  auto limitMs = static_cast<std::int64_t>(plan_->distanceM / c_.minTravelSpeedMps * 1000) + 30'000;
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
  auto p = planNext(planner_, {host.position.x, host.position.z}, list, excluded());
  if (!p) return;
  if (p->available || !plan_ || keyOf(p->mine) != keyOf(plan_->mine)) {
    plan(host, list);
    return;
  }
  plan_->mine.remainingMs = p->mine.remainingMs;
  if (const auto* obj = matchObject(mines, plan_->mine); obj && p->mine.remainingMs <= 0) {
    beginGathering(host, *obj, keyOf(plan_->mine));
    return;
  }
  double d = std::hypot(double(host.position.x) - plan_->mine.x, double(host.position.z) - plan_->mine.z);
  if (d > c_.arrivedM) sendMove({static_cast<float>(plan_->mine.x), host.position.y, static_cast<float>(plan_->mine.z)}, false);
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
    double d = distance2d(host.position, m.position);
    if (d <= bestD) {
      bestD = d;
      best = m;
    }
  }
  return best;
}

void GatheringEngine::patrol(const game::HostState& host, const std::vector<game::Mine>& mines) {
  if (auto mine = nearbyMine(host, mines)) {
    beginGathering(host, *mine, std::nullopt);
    return;
  }
  if (c_.waypoints.empty()) return;  // nowhere to patrol: wait for the map list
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
  sendMove({c_.waypoints[waypoint_].x, host.position.y, c_.waypoints[waypoint_].z}, true);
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

void GatheringEngine::beginGathering(const game::HostState& host, const game::Mine& mine, std::optional<MapKey> key) {
  target_ = Target{mine, key, "G" + std::to_string(clock_.epochMs()) + "-" + std::to_string(++attemptSeq_), clock_.monoMs()};
  phase_ = Phase::Approaching;
  bus_.emit(ev::GatheringStarted{target_->attemptId, sessionId_, mine.id, mine.tid, nameOf(mine.info),
                                 std::string(game::categoryName(mine.info->category)),
                                 round1(distance2d(host.position, mine.position))});
  lastMoveMs_ = 0;
}

static const game::Mine* findById(const std::vector<game::Mine>& mines, std::uint32_t id) {
  for (auto& m : mines)
    if (m.id == id) return &m;
  return nullptr;
}

void GatheringEngine::approach(const game::HostState& host, const std::vector<game::Mine>& mines) {
  if (!target_) return;
  auto& t = *target_;
  if (!findById(mines, t.mine.id)) {
    fail("vanished_before_gather", false);
    return;
  }
  double d = distance2d(host.position, t.mine.position);
  auto now = clock_.monoMs();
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
  if (action.kind == game::ActionKind::Gathering) t.seenGather = true;
  bool present = findById(mines, t.mine.id) != nullptr;
  double d = distance2d(host.position, t.mine.position);
  if (!present) {
    if (t.seenGather && d <= c_.vanishRangeM)
      succeed();
    else
      fail(t.seenGather ? "vanished_far" : "vanished_without_gather", false);
    return;
  }
  if (!t.seenGather && now - t.gatherSentMs > c_.gatherStartTimeoutMs) {
    if (t.gatherSends >= 2) {
      fail("no_gather_action", true);
      return;
    }
    if (d > c_.gatherRangeM) {
      phase_ = Phase::Approaching;  // drifted away: walk back
      return;
    }
    exec_.gather(t.mine.id);
    t.gatherSentMs = now;
    ++t.gatherSends;
    return;
  }
  if (now - t.gatherSentMs > c_.gatherTimeoutMs) fail("gather_timeout", true);
}

void GatheringEngine::succeed() {
  if (!target_) return;
  auto& t = *target_;
  ++sessionGathered_;
  ++totalGathered_;
  failures_.erase(t.mine.id);
  if (t.key) {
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
                      {"waypoint", waypoint_}};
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
