#include "features/gathering.h"

#include <cmath>

namespace tcg::features {

using game::distance2d;
namespace ev = tcg::events;

GatheringEngine::GatheringEngine(RouteConfig config, ActionExecutor& executor, observability::EventBus& bus,
                                 const platform::Clock& clock)
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {}

const char* GatheringEngine::phaseName(Phase p) {
  switch (p) {
    case Phase::Stopped: return "stopped";
    case Phase::Paused: return "paused";
    case Phase::Walking: return "walking";
    case Phase::Approaching: return "approaching";
    case Phase::Gathering: return "gathering";
  }
  return "?";
}

void GatheringEngine::start() {
  if (c_.waypoints.empty() || phase_ != Phase::Stopped) return;
  waypoint_ = 0;
  phase_ = Phase::Walking;
  beginLap();
}

void GatheringEngine::stop() {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  target_.reset();
  exec_.stop();
}

void GatheringEngine::setPaused(bool paused) {
  if (phase_ == Phase::Stopped) return;
  if (paused && phase_ != Phase::Paused) {
    resumePhase_ = phase_;
    phase_ = Phase::Paused;
  } else if (!paused && phase_ == Phase::Paused) {
    // A Gathering interrupted by a Challenge restarts its approach; nothing is counted.
    phase_ = target_ ? Phase::Approaching : Phase::Walking;
    if (target_) {
      target_->seenGather = false;
      target_->gatherSends = 0;
      target_->startedMs = clock_.monoMs();
    }
    lastMoveMs_ = 0;
    waypointProgressMs_ = clock_.monoMs();
    bestWaypointDist_ = 1e9;
  }
}

void GatheringEngine::beginLap() {
  lapId_ = "L" + platform::stampUtc(clock_.epochMs());
  lapStartMs_ = clock_.monoMs();
  lapGathered_ = lapFailed_ = 0;
  bestWaypointDist_ = 1e9;
  waypointProgressMs_ = clock_.monoMs();
  bus_.emit(ev::RouteLapStarted{lapId_, static_cast<std::int64_t>(c_.waypoints.size()), c_.radiusM});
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
  switch (phase_) {
    case Phase::Walking: walk(*view.host, *mines); break;
    case Phase::Approaching: approach(*view.host, *mines, *view.action); break;
    case Phase::Gathering: gather(*view.host, *mines, *view.action); break;
    default: break;
  }
}

std::optional<game::Mine> GatheringEngine::pickMine(const game::HostState& host, const std::vector<game::Mine>& mines) const {
  std::optional<game::Mine> best;
  double bestD = c_.radiusM;
  auto now = clock_.monoMs();
  for (auto& m : mines) {
    if (!m.info || !c_.categories.count(m.info->category)) continue;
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

void GatheringEngine::sendMove(const platform::Vec3& to, bool force) {
  auto now = clock_.monoMs();
  bool sameTarget = std::fabs(to.x - lastMoveTo_.x) < 0.5f && std::fabs(to.z - lastMoveTo_.z) < 0.5f;
  if (!force && sameTarget && now - lastMoveMs_ < c_.reissueMs) return;
  exec_.moveTo(to);
  lastMoveMs_ = now;
  lastMoveTo_ = to;
}

void GatheringEngine::walk(const game::HostState& host, const std::vector<game::Mine>& mines) {
  if (auto mine = pickMine(host, mines)) {
    target_ = Target{*mine, "G" + std::to_string(clock_.epochMs()) + "-" + std::to_string(++attemptSeq_), clock_.monoMs()};
    phase_ = Phase::Approaching;
    bus_.emit(ev::GatheringStarted{target_->attemptId, lapId_, mine->id, mine->tid, std::string(mine->info->name),
                                   std::string(game::categoryName(mine->info->category)),
                                   std::round(distance2d(host.position, mine->position) * 10) / 10});
    lastMoveMs_ = 0;
    return;
  }
  // Waypoints carry no height: walk at the character's current height, as the Client does.
  const platform::Vec3 wp{c_.waypoints[waypoint_].x, host.position.y, c_.waypoints[waypoint_].z};
  double d = distance2d(host.position, wp);
  auto now = clock_.monoMs();
  if (d <= c_.waypointReachedM) {
    bus_.emit(ev::RouteWaypointReached{lapId_, static_cast<std::int64_t>(waypoint_)});
  } else {
    if (d < bestWaypointDist_ - 1.0) {
      bestWaypointDist_ = d;
      waypointProgressMs_ = now;
    }
    if (now - waypointProgressMs_ < c_.waypointStuckMs) {
      sendMove(wp, false);
      return;
    }
    bus_.emit(ev::RouteWaypointSkipped{lapId_, static_cast<std::int64_t>(waypoint_), (now - waypointProgressMs_) / 1000});
  }
  ++waypoint_;
  bestWaypointDist_ = 1e9;
  waypointProgressMs_ = now;
  if (waypoint_ >= c_.waypoints.size()) {
    waypoint_ = 0;
    bus_.emit(ev::RouteLapCompleted{lapId_, lapGathered_, lapFailed_, now - lapStartMs_});
    beginLap();
  }
  sendMove({c_.waypoints[waypoint_].x, host.position.y, c_.waypoints[waypoint_].z}, true);
}

static const game::Mine* findById(const std::vector<game::Mine>& mines, std::uint32_t id) {
  for (auto& m : mines)
    if (m.id == id) return &m;
  return nullptr;
}

void GatheringEngine::approach(const game::HostState& host, const std::vector<game::Mine>& mines, const game::ActionState&) {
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
    t.startedMs = t.startedMs ? t.startedMs : now;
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
  ++lapGathered_;
  ++totalGathered_;
  failures_.erase(t.mine.id);
  bus_.emit(ev::GatheringGathered{t.attemptId, t.mine.id, t.mine.tid, std::string(t.mine.info->name),
                                  std::string(game::categoryName(t.mine.info->category)), clock_.monoMs() - t.startedMs});
  target_.reset();
  phase_ = Phase::Walking;
  lastMoveMs_ = 0;
  waypointProgressMs_ = clock_.monoMs();
  bestWaypointDist_ = 1e9;
}

void GatheringEngine::fail(const std::string& reason, bool countAgainstMine) {
  if (!target_) return;
  auto& t = *target_;
  int failures = 0;
  if (countAgainstMine) {
    failures = ++failures_[t.mine.id];
    if (failures >= c_.failuresToSkipMine) {
      skipUntil_[t.mine.id] = clock_.monoMs() + c_.skipMineMs;
      failures_.erase(t.mine.id);
    }
    ++lapFailed_;
    ++totalFailed_;
  }
  bus_.emit(ev::GatheringFailed{t.attemptId, t.mine.id, t.mine.tid, std::string(t.mine.info->name), reason, failures});
  target_.reset();
  phase_ = Phase::Walking;
  lastMoveMs_ = 0;
  waypointProgressMs_ = clock_.monoMs();
  bestWaypointDist_ = 1e9;
}

nlohmann::json GatheringEngine::status() const {
  nlohmann::json j = {
      {"phase", phaseName(phase_)}, {"lap_id", lapId_},           {"waypoint", waypoint_},  {"lap_gathered", lapGathered_},
      {"lap_failed", lapFailed_},   {"gathered", totalGathered_}, {"failed", totalFailed_}, {"skipped_mines", skipUntil_.size()}};
  if (target_)
    j["target"] = {{"mine_id", target_->mine.id},
                   {"tid", target_->mine.tid},
                   {"name", target_->mine.info->name},
                   {"seen_gather", target_->seenGather}};
  return j;
}

}  // namespace tcg::features
