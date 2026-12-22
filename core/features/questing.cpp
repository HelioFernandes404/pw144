#include "features/questing.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
double dist(const platform::Vec3& a, const QuestPoint& p) { return distanceTo(a, p); }

}  // namespace

const char* QuestEngine::phaseName(Phase p) {
  switch (p) {
    case Phase::Stopped: return "stopped";
    case Phase::Planning: return "planning";
    case Phase::Walking: return "walking";
    case Phase::Hello: return "hello";
    case Phase::Serving: return "serving";
    case Phase::Hunting: return "hunting";
    case Phase::Visiting: return "visiting";
    case Phase::Idle: return "idle";
  }
  return "?";
}

QuestEngine::QuestEngine(QuestConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
    : c_(std::move(config)),
      exec_(executor),
      bus_(bus),
      clock_(clock),
      hunt_(c_, bus, clock),
      refusals_(clock),
      npc_(c_.service, executor, clock) {}

void QuestEngine::start() {
  if (phase_ != Phase::Stopped) return;
  phase_ = Phase::Planning;
  accepted_ = delivered_ = refused_ = 0;
  hunt_.reset();
  idleReason_.clear();
  bus_.emit(ev::QuestStarted{0, static_cast<std::int64_t>(c_.catalog.size())});
}

void QuestEngine::stop(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  hunt_.reset();
  cancelNav();
  bus_.emit(ev::QuestStopped{reason, accepted_, delivered_});
}

nlohmann::json QuestEngine::status() const {
  nlohmann::json j{{"phase", phaseName(phase_)}, {"task", task_},           {"npc_tid", npcTid_},
                   {"accepted", accepted_},      {"delivered", delivered_}, {"refused", refused_}};
  if (const auto& h = hunt_.request()) j["hunt"] = {{"task", h->task}, {"x", h->x}, {"z", h->z}, {"tids", h->tids}};
  if (phase_ == Phase::Idle) j["idle"] = idleReason_;
  return j;
}

void QuestEngine::refuse(std::uint32_t task, const std::string& reason) {
  npc_.close();
  cancelNav();
  bool far = reason == "unreachable" || reason == "stuck" || reason == "hunt_stalled";
  auto base = far ? c_.unreachableSkipMs : c_.refuseSkipMs;
  // A finished task is worth a lot: a blocked walk to its deliverer (mobs on the way) is retried soon.
  if (service_ == Service::Return && task == task_ && (reason == "stuck" || reason == "unreachable")) base = c_.deliverRetryMs;
  refusals_.add(task, base);
  ++refused_;
  bus_.emit(ev::QuestRefused{task, reason});
  phase_ = Phase::Planning;
}

void QuestEngine::cancelNav() {
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
}

std::optional<QuestPoint> QuestEngine::nearestNpcSpawn(std::uint32_t tid, const platform::Vec3& from) const {
  return nearestSpawn(c_, c_.npcSpawns, tid, from, allowCross_);
}

bool QuestEngine::complete(const game::ActiveQuest& q, const QuestView& v) const {
  return questComplete(q, v.items ? &*v.items : nullptr, clock_.epochMs() / 1000);
}

void QuestEngine::begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v) {
  if (!v.host || !v.active) return;
  auto p = nearestNpcSpawn(npc, v.host->position);
  if (!p) return;
  task_ = task;
  npcTid_ = npc;
  service_ = s;
  dest_ = *p;
  phase_ = Phase::Walking;
  phaseMs_ = clock_.monoMs();
  lastMoveMs_ = 0;
  npc_.reset();
  cancelNav();
  progressMs_ = phaseMs_;
  bestDist_ = dist(v.host->position, *p);
  hunt_.reset();
  std::string name;
  if (auto* q = findActive(*v.active, task)) name = q->name;
  for (const auto& t : c_.catalog)
    if (name.empty() && t.id == task) name = t.name;
  name_ = name;
  bus_.emit(ev::QuestTargetChosen{task, name,
                                  s == Service::Accept   ? "accept"
                                  : s == Service::Return ? "deliver"
                                                         : "buy",
                                  npc, p->x, p->z, dist(v.host->position, *p)});
}

double QuestEngine::spawnDistance(std::uint32_t tid, const platform::Vec3& from) const {
  auto p = nearestNpcSpawn(tid, from);
  if (!p) p = nearestSpawn(c_, c_.mobSpawns, tid, from, allowCross_);
  return p ? dist(from, *p) : -1.0;
}

Eligibility QuestEngine::check(const game::TaskInfo& t, const QuestView& v) const {
  return eligibility(c_, t, v, refusals_.skipped(t.id), factsLoaded_, allowCross_);
}

std::vector<const game::TaskInfo*> QuestEngine::candidates(const QuestView& v) const {
  std::vector<std::pair<double, const game::TaskInfo*>> out;
  for (const auto& t : c_.catalog)
    if (auto e = check(t, v); e.candidate()) out.emplace_back(e.giverM, &t);
  std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.second->exp != b.second->exp ? a.second->exp > b.second->exp : a.first < b.first;
  });
  std::vector<const game::TaskInfo*> r;
  for (auto& [d, t] : out) r.push_back(t);
  return r;
}

nlohmann::json QuestEngine::rejections(const QuestView& v) const {
  nlohmann::json out = nlohmann::json::object();
  if (!v.character) return out;
  std::vector<const game::TaskInfo*> byExp;
  for (const auto& t : c_.catalog)
    if (t.levelMin + 15 >= v.character->level) byExp.push_back(&t);  // the others are long outgrown: noise
  std::stable_sort(byExp.begin(), byExp.end(), [](const auto* a, const auto* b) { return a->exp > b->exp; });
  for (const auto* t : byExp) {
    auto e = check(*t, v);
    if (!e.relevant) continue;
    auto& entry = out[e.candidate() ? "candidate" : e.rejected];
    if (entry.is_null()) entry = {{"count", 0}, {"ids", nlohmann::json::array()}};
    entry["count"] = entry["count"].get<int>() + 1;
    if (entry["ids"].size() < 8) entry["ids"].push_back(t->id);
  }
  return out;
}

int QuestEngine::expOf(std::uint32_t task) const {
  for (const auto& t : c_.catalog)
    if (t.id == task || std::any_of(t.steps.begin(), t.steps.end(), [&](const auto& s) { return s.id == task; })) return t.exp;
  return 0;
}

void QuestEngine::plan(const QuestView& v) {
  std::string reason;
  allowCross_ = false;
  if (planRound(v, reason)) return;
  if (c_.crossable) {  // nothing left on this island: the others
    allowCross_ = true;
    if (planRound(v, reason)) return;
  }
  if (phase_ != Phase::Idle || idleReason_ != reason) bus_.emit(ev::QuestIdle{reason});
  idleReason_ = reason;
  phase_ = Phase::Idle;
}

// One round of choosing; false: nothing to do (why in `reason`).
bool QuestEngine::planRound(const QuestView& v, std::string& reason) {
  if (!v.host || !v.active || !v.finished) return false;
  // A hunted task the server closed on its own (no deliver NPC): count it.
  if (const auto& h = hunt_.request(); h && v.finished->contains(h->task) && !findActive(*v.active, h->task)) {
    ++delivered_;
    bus_.emit(ev::QuestDelivered{h->task, "", 0});
    hunt_.reset();
  }
  const auto tasks = workable(v);
  if (planDelivery(v, tasks) || planClosing(v, tasks) || planVisit(v, tasks) || planHunt(v, tasks)) return true;
  hunt_.reset();
  return planAccept(v, reason);
}

QuestEngine::Tasks QuestEngine::workable(const QuestView& v) const {
  if (!v.active) return {};
  auto out = withoutRoots(*v.active, c_.excludedRoots);
  std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return expOf(a.id) > expOf(b.id); });
  return out;
}

bool QuestEngine::planDelivery(const QuestView& v, const Tasks& tasks) {
  if (!v.host) return false;
  for (const auto& q : tasks) {
    if (allowCross_ && expOf(q.id) < c_.crossMinExp) continue;  // not worth a crossing
    if (q.child >= 0 || !q.deliverNpc || refusals_.skipped(q.id)) continue;
    auto p = nearestNpcSpawn(q.deliverNpc, v.host->position);
    if (!p || dist(v.host->position, *p) > c_.giverMaxDistM || !complete(q, v)) continue;
    begin(q.id, q.deliverNpc, Service::Return, v);
    return true;
  }
  return false;
}

// A finished step without a deliverer closes by itself: wait for what comes next.
bool QuestEngine::planClosing(const QuestView& v, const Tasks& tasks) {
  auto now = clock_.monoMs();
  for (const auto& q : tasks) {
    if (q.child >= 0 || q.parent < 0 || q.deliverNpc || !complete(q, v)) continue;
    if (closing_ != q.id) closing_ = q.id, closingMs_ = now;
    if (now - closingMs_ > c_.closeWaitMs) continue;
    hunt_.reset();
    phase_ = Phase::Planning;
    return true;
  }
  return false;
}

// Places to stand in.
bool QuestEngine::planVisit(const QuestView& v, const Tasks& tasks) {
  if (!v.host) return false;
  const auto& here = v.host->position;
  for (const auto& q : tasks) {
    if (q.method != 4 || q.child >= 0 || q.sites.empty() || q.siteMap != 1 || refusals_.skipped(q.id)) continue;
    const auto& b = q.sites.front();
    QuestPoint centre{(b.minX + b.maxX) / 2, here.y, (b.minZ + b.maxZ) / 2}, at{here.x, here.y, here.z};
    if (dist(here, centre) > c_.giverMaxDistM) continue;
    if (c_.reachable && !c_.reachable(at, centre) && !(allowCross_ && c_.crossable && c_.crossable(at, centre))) continue;
    hunt_.reset();
    task_ = q.id;
    name_ = q.name;
    npcTid_ = 0;
    site_ = b;
    dest_ = centre;
    phase_ = Phase::Visiting;
    phaseMs_ = clock_.monoMs();
    lastMoveMs_ = 0;
    siteMs_ = -1;
    cancelNav();
    bus_.emit(ev::QuestTargetChosen{q.id, q.name, "visit", 0, centre.x, centre.z, dist(here, centre)});
    return true;
  }
  return false;
}

bool QuestEngine::planHunt(const QuestView& v, const Tasks& tasks) {
  if (!v.host) return false;
  auto nearest = [&](std::uint32_t tid, const std::vector<QuestPoint>& tried) {
    return nearestSpawn(c_, c_.mobSpawns, tid, v.host->position, allowCross_, tried);
  };
  for (const auto& q : tasks) {
    if (q.method != 1 || q.monsters.empty() || refusals_.skipped(q.id) || complete(q, v)) continue;
    auto r = hunt_.update(q, v, expOf(q.id), nearest);
    if (r == HuntTracker::Result::None) continue;
    if (r == HuntTracker::Result::Hunting) {
      phase_ = Phase::Hunting;
    } else {
      task_ = q.id;
      refuse(q.id, r == HuntTracker::Result::Stalled ? "hunt_stalled" : "unreachable");
    }
    return true;
  }
  return false;
}

// The planner's order when there is one, else the most exp.
bool QuestEngine::planAccept(const QuestView& v, std::string& reason) {
  auto cands = candidates(v);
  const game::TaskInfo* pick = nullptr;
  reason = "no task to accept, hunt or deliver nearby";
  if (plan_) {
    for (auto id : *plan_) {
      auto it = std::find_if(cands.begin(), cands.end(), [id](const game::TaskInfo* t) { return t->id == id; });
      if (it != cands.end()) {
        pick = *it;
        break;
      }
    }
    if (!pick && !cands.empty()) reason = "the planner chose none of the tasks";
  } else if (planAskedMs_ >= 0 && clock_.monoMs() - planAskedMs_ < c_.planWaitMs && !cands.empty()) {
    return true;  // the planner is thinking
  } else if (!cands.empty()) {
    pick = cands.front();
  }
  if (!pick) return false;
  std::uint32_t missingTid = 0;
  int missing = missingNeeded(*pick, v.items ? &*v.items : nullptr, missingTid);
  if (missing > 0) {
    auto offer = c_.shopOffers.find(missingTid);
    if (offer == c_.shopOffers.end()) return false;  // filtered out by candidates()
    begin(pick->id, offer->second.npc, Service::Buy, v);
    if (phase_ != Phase::Walking) return true;
    buy_ = {Service::Buy, missingTid, offer->second.index, missing};
    buyBefore_ = v.items ? itemCount(missingTid, *v.items) : 0;
    return true;
  }
  begin(pick->id, pick->giverNpc, Service::Accept, v);
  return true;
}

void QuestEngine::walk(const QuestView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  if (dist(v.host->position, dest_) <= c_.npcRangeM) {
    const auto* npc = nearestNpc(v.npcs, npcTid_, v.host->position, 15);
    if (!npc) return refuse(task_, "npc_not_found");
    if (game::distance2d(npc->position, v.host->position) > c_.npcRangeM) {
      // coord_data's spot is approximate: walk to where the NPC really stands (services need ~5 m).
      dest_ = {npc->position.x, v.host->position.y, npc->position.z};
      if (now - lastMoveMs_ >= c_.moveReissueMs) {
        exec_.moveTo({dest_.x, dest_.y, dest_.z});
        lastMoveMs_ = now;
      }
      return;
    }
    auto greeted = npc_.greet(v.host->position, npc->id);
    if (greeted == NpcService::Greet::Failed) return refuse(task_, "hello_failed");
    if (greeted == NpcService::Greet::Greeted) phase_ = Phase::Hello;
    return;
  }
  if (c_.nav && (navUsed_ || dist(v.host->position, dest_) > c_.navMinM)) {
    // Long trip: the Navigator walks it (legs, recovery ladder, advisor); the last metres are ours.
    auto& nav = *c_.nav;
    if (!navUsed_) {
      nav.go(dest_.x, dest_.z, "quest", v.host->position);
      navUsed_ = true;
    }
    auto st = nav.tick({v.host->position, v.motion});
    if (st == Navigator::Status::Failed || now - phaseMs_ > c_.navTimeoutMs) return refuse(task_, "unreachable");
    if (st != Navigator::Status::Arrived) return;
    navUsed_ = false;
    phaseMs_ = progressMs_ = now;
    bestDist_ = dist(v.host->position, dest_);
  }
  if (now - phaseMs_ > c_.walkTimeoutMs) return refuse(task_, "unreachable");
  if (double d = dist(v.host->position, dest_); d < bestDist_ - 3) {
    bestDist_ = d;
    progressMs_ = now;
  } else if (now - progressMs_ > c_.stuckMs) {
    return refuse(task_, "stuck");
  }
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    exec_.moveTo({dest_.x, dest_.y, dest_.z});
    lastMoveMs_ = now;
  }
}

void QuestEngine::serve(const QuestView& v) {
  if (!v.active) return;
  if (phase_ == Phase::Hello) {
    auto sent = npc_.send(service_ == Service::Buy ? buy_ : NpcRequest{service_, task_});
    if (sent == NpcService::Send::Failed) return refuse(task_, "send_failed");
    if (sent == NpcService::Send::Sent) phase_ = Phase::Serving;
    return;
  }
  if (served(v)) {
    npc_.close();
    phase_ = Phase::Planning;
    return;
  }
  switch (npc_.overdue()) {
    case NpcService::Reply::Waiting: return;
    case NpcService::Reply::Retry:  // no answer: talk again, standing still
      phase_ = Phase::Walking;
      phaseMs_ = progressMs_ = clock_.monoMs();
      return;
    case NpcService::Reply::Refused:
      return refuse(task_, service_ == Service::Buy      ? "buy_failed"
                           : service_ == Service::Accept ? "accept_refused"
                                                         : "return_refused");
  }
}

// The outcome of the service, read back from memory; counted and reported when it shows.
bool QuestEngine::served(const QuestView& v) {
  if (!v.active) return false;
  bool active = findActive(*v.active, task_) != nullptr;
  switch (service_) {
    case Service::Buy:
      if (!v.items || itemCount(buy_.id, *v.items) < buyBefore_ + buy_.count) return false;
      bus_.emit(ev::QuestBought{task_, buy_.id, buy_.count, npcTid_});
      return true;
    case Service::Accept:
      if (!active) return false;
      ++accepted_;
      bus_.emit(ev::QuestAccepted{task_, name_, npcTid_});
      return true;
    case Service::Return:
      if (active) return false;
      ++delivered_;
      bus_.emit(ev::QuestDelivered{task_, name_, npcTid_});
      return true;
  }
  return false;
}

void QuestEngine::visit(const QuestView& v) {
  if (!v.host || !v.active) return;
  auto now = clock_.monoMs();
  const auto& p = v.host->position;
  if (!findActive(*v.active, task_)) {  // closed: the next step, or the whole task
    cancelNav();
    phase_ = Phase::Planning;
    return;
  }
  // A little inside the box, so that a step back does not leave it.
  auto within = [](float v0, float lo, float hi) {
    float in = std::min(3.0F, (hi - lo) / 4);
    return v0 >= lo + in && v0 <= hi - in;
  };
  if (within(p.x, site_.minX, site_.maxX) && within(p.z, site_.minZ, site_.maxZ)) {
    if (siteMs_ < 0) {
      siteMs_ = now;
      cancelNav();
      exec_.moveTo({p.x, p.y, p.z});
    }
    if (now - siteMs_ > c_.siteWaitMs) refuse(task_, "site_ignored");
    return;
  }
  siteMs_ = -1;
  if (now - phaseMs_ > c_.navTimeoutMs) return refuse(task_, "unreachable");
  if (c_.nav) {
    if (!navUsed_) {
      c_.nav->go(dest_.x, dest_.z, "quest", p);
      navUsed_ = true;
    }
    if (c_.nav->tick({p, v.motion}) == Navigator::Status::Failed) refuse(task_, "unreachable");
  } else if (now - lastMoveMs_ >= c_.moveReissueMs) {
    exec_.moveTo({dest_.x, dest_.y, dest_.z});
    lastMoveMs_ = now;
  }
}

void QuestEngine::tick(const QuestView& v) {
  if (phase_ == Phase::Stopped || paused_) return;
  if (!v.host || !v.character || !v.active || !v.finished) return;
  switch (phase_) {
    case Phase::Walking: return walk(v);
    case Phase::Visiting: return visit(v);
    case Phase::Hello:
    case Phase::Serving: return serve(v);
    default: return plan(v);
  }
}

}  // namespace tcg::features
