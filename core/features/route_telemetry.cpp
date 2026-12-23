#include "features/route_telemetry.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;
using nlohmann::json;

namespace {
double round1(double v) { return std::round(v * 10) / 10; }
double seconds(std::int64_t ms) { return round1(static_cast<double>(ms) / 1000); }
}  // namespace

void RouteTelemetry::tick(const std::optional<game::HostState>& host, std::optional<int> hp, const Monsters& monsters) {
  if (!host) {  // not in the world: neither the way nor the HP goes on from here
    last_.reset();
    lastHp_.reset();
    return;
  }
  const auto& at = host->position;
  if (visit_ && last_) {
    double moved = std::hypot(double(at.x) - last_->x, double(at.y) - last_->y, double(at.z) - last_->z);
    if (moved <= kJumpM) visit_->movedM += moved;
  }
  last_ = at;
  if (!hp) return;
  int lost = lastHp_ ? *lastHp_ - *hp : 0;
  lastHp_ = hp;
  if (lost > 0) hit(*host, *hp, lost, monsters);
}

void RouteTelemetry::hit(const game::HostState& host, int hp, int lost, const Monsters& monsters) {
  auto now = clock_.monoMs();
  bool tick = ticks_.add(lost, now);
  if (visit_) {
    ++(tick ? visit_->ticks : visit_->hits);
    visit_->hpLost += lost;
  }
  if (tick) return;
  if (now - lastAttackMs_ < kAttackEveryMs) return;
  lastAttackMs_ = now;
  struct Near {
    const game::Monster* monster;
    double distanceM;
  };
  std::vector<Near> near;
  auto all = monsters ? monsters() : std::nullopt;
  if (all)
    for (const auto& m : *all)
      if (double d = game::distance2d(host.position, m.position); d <= kNearM) near.push_back({&m, d});
  std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.distanceM < b.distanceM; });
  auto total = near.size();
  if (near.size() > kMaxMonsters) near.resize(kMaxMonsters);
  json list = json::array();
  for (const auto& n : near)
    list.push_back({{"tid", n.monster->tid},
                    {"level", n.monster->level},
                    {"distance_m", round1(n.distanceM)},
                    {"above_m", round1(double(n.monster->position.y) - host.position.y)}});
  bus_.emit(ev::RouteAttacked{visit_ ? visit_->decisionId : "", visit_ && visit_->gatherMs ? "mine" : "way",
                              round1(host.position.x), round1(host.position.y), round1(host.position.z), hp, lost,
                              all.has_value(), static_cast<std::int64_t>(total), std::move(list)});
}

void RouteTelemetry::observe(std::string_view event, const json& f) {
  if (event == ev::RouteDecision::kName) return open(f);
  if (!visit_) return;
  if (event == ev::GatheringStarted::kName) {
    if (!visit_->gatherMs) visit_->gatherMs = clock_.monoMs();
  } else if (event == ev::GatheringGathered::kName) {
    close("gathered", "");
  } else if (event == ev::GatheringFailed::kName) {
    auto reason = f.value("reason", "");
    bool attacked = reason == "attacked";
    close(attacked ? "attacked" : "failed", attacked && !visit_->evaded.empty() ? visit_->evaded : reason);
  } else if (event == ev::RouteEvade::kName) {
    visit_->evaded = f.value("reason", "");
  } else if (event == ev::RouteMineGone::kName) {
    close("gone", f.value("reason", ""));
  } else if (event == ev::HostDied::kName) {
    died_ = true;  // closed in flush(): the fatal hit is counted by this tick, after the event
  } else if (event == ev::RouteFallback::kName) {
    if (!visit_->gatherMs) close("replaced", "patrol");  // what the patrol gathers is another Mine
  } else if (event == ev::RouteSessionEnded::kName) {
    close("stopped", f.value("reason", ""));
  } else if (event == ev::ChallengeOpened::kName) {
    ++visit_->challenges;
  }
}

void RouteTelemetry::open(const json& d) {
  close("replaced", "");
  const auto& from = d.at("from");
  const auto& mine = d.at("chosen");
  Visit v;
  v.sessionId = d.value("session_id", "");
  v.decisionId = d.value("decision_id", "");
  v.fromX = from.at(0).get<double>();
  v.fromZ = from.at(2).get<double>();
  v.tid = mine.value("tid", 0u);
  v.x = mine.value("x", 0.0);
  v.z = mine.value("z", 0.0);
  v.distanceM = mine.value("distance_m", 0.0);
  v.expectedS = mine.value("expected_s", 0.0);
  v.available = mine.value("remaining_s", 0) <= 0;
  v.startMs = clock_.monoMs();
  visit_ = std::move(v);
}

void RouteTelemetry::close(const std::string& outcome, const std::string& reason) {
  if (!visit_) return;
  visit_->outcome = outcome;
  visit_->reason = reason;
  visit_->endMs = clock_.monoMs();
  done_.push_back(std::move(*visit_));
  visit_.reset();
}

void RouteTelemetry::flush() {
  if (std::exchange(died_, false)) close("died", "");
  for (const auto& v : done_) {
    auto arrivedMs = v.gatherMs ? v.gatherMs : v.endMs;
    bus_.emit(ev::RouteVisit{v.sessionId,
                             v.decisionId,
                             v.tid,
                             v.x,
                             v.z,
                             v.outcome,
                             v.reason,
                             v.available,
                             v.fromX,
                             v.fromZ,
                             v.distanceM,
                             round1(v.movedM),
                             v.expectedS,
                             seconds(v.endMs - v.startMs),
                             seconds(arrivedMs - v.startMs),
                             seconds(v.endMs - arrivedMs),
                             v.hits,
                             v.ticks,
                             v.hpLost,
                             v.challenges});
  }
  done_.clear();
}

}  // namespace tcg::features
