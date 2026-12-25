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
      active_(c_, refusals_, bus, clock),
      npc_(c_.service, executor, clock) {
  if (c_.activeOnly) c_.giverMaxDistM = c_.activeMaxDistM;
}

void QuestEngine::start() {
  if (phase_ != Phase::Stopped) return;
  phase_ = Phase::Planning;
  accepted_ = delivered_ = refused_ = 0;
  hunt_.reset();
  active_.reset();
  idleReason_.clear();
  bus_.emit(ev::QuestStarted{0, static_cast<std::int64_t>(c_.catalog.size())});
}

void QuestEngine::stop(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  if (errand_) closeErrand(ErrandReport::State::Failed, reason);
  hunt_.reset();
  cancelNav();
  bus_.emit(ev::QuestStopped{reason, accepted_, delivered_});
}

nlohmann::json QuestEngine::status() const {
  nlohmann::json j{{"phase", phaseName(phase_)}, {"task", task_},           {"npc_tid", npcTid_},
                   {"accepted", accepted_},      {"delivered", delivered_}, {"refused", refused_}};
  if (const auto& h = hunt_.request()) j["hunt"] = {{"task", h->task}, {"x", h->x}, {"z", h->z}, {"tids", h->tids}};
  if (phase_ == Phase::Idle) j["idle"] = idleReason_;
  if (c_.activeOnly) j["active"] = active_.describe();
  return j;
}

void QuestEngine::refuse(std::uint32_t task, const std::string& reason) {
  npc_.close();
  cancelNav();
  bool far = reason == "unreachable" || reason == "stuck" || reason == "hunt_stalled";
  auto base = far ? c_.unreachableSkipMs : c_.refuseSkipMs;
  // A finished task is worth a lot: a blocked walk to its deliverer (mobs on the way) is retried soon.
  bool again = reason == "stuck" || reason == "unreachable" || (c_.activeOnly && reason == "return_refused");
  if (service_ == Service::Return && task == task_ && again) base = c_.deliverRetryMs;
  refusals_.add(task, base, reason);
  ++refused_;
  bus_.emit(ev::QuestRefused{task, reason});
  phase_ = Phase::Planning;
  if (errand_) closeErrand(ErrandReport::State::Failed, reason);
}

// A Task asked for by name is tried again, whatever refused it before.
void QuestEngine::setOnly(std::set<std::uint32_t> only) {
  for (auto task : only) refusals_.forget(task);
  active_.setOnly(std::move(only));
}

void QuestEngine::cancelNav() {
  aside_.reset();
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
}

std::optional<QuestPoint> QuestEngine::nearestNpcSpawn(std::uint32_t tid, const platform::Vec3& from) const {
  return nearestSpawn(c_, c_.npcSpawns, tid, from, allowCross_);
}

bool QuestEngine::complete(const game::ActiveQuest& q, const QuestView& v) const {
  return questComplete(q, v.items ? &*v.items : nullptr, clock_.epochMs() / 1000);
}

void QuestEngine::begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v, std::optional<QuestPoint> at) {
  if (!v.host || !v.active) return;
  auto p = at ? at : nearestNpcSpawn(npc, v.host->position);
  if (!p) return;
  task_ = task;
  npcTid_ = npc;
  service_ = s;
  dest_ = *p;
  phase_ = Phase::Walking;
  phaseMs_ = clock_.monoMs();
  lastMoveMs_ = 0;
  orders_.clear();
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

std::uint32_t QuestEngine::rootOf(std::uint32_t id) const {
  for (const auto& t : c_.catalog)
    if (t.id == id || std::any_of(t.steps.begin(), t.steps.end(), [&](const auto& s) { return s.id == id; })) return t.id;
  return id;
}

int QuestEngine::expOf(std::uint32_t task) const {
  for (const auto& t : c_.catalog)
    if (t.id == task || std::any_of(t.steps.begin(), t.steps.end(), [&](const auto& s) { return s.id == task; })) return t.exp;
  return 0;
}

void QuestEngine::work(const ActiveWork& w, const game::ActiveQuest& q, const QuestView& v) {
  if (!v.host) return;
  if (w.state == ActiveWork::State::Hunt) return huntTask(q, v);
  if (w.state == ActiveWork::State::Visit) return beginVisit(q, v.host->position);
  begin(q.id, q.deliverNpc, Service::Return, v, w.at);
}

void QuestEngine::run(Errand e) {
  if (phase_ == Phase::Stopped) start();
  npc_.close();
  cancelNav();
  hunt_.reset();
  refusals_.forget(e.task);
  active_.handIn().root = e.task;
  errand_ = e;
  report_ = {ErrandReport::State::Running, ""};
  phase_ = Phase::Planning;
}

void QuestEngine::endErrand() {
  if (errand_) closeErrand(ErrandReport::State::None, "");
  report_ = {};
}

QuestEngine::ErrandReport QuestEngine::errand() const {
  if (errand_ && phase_ == Phase::Idle) return {ErrandReport::State::Paused, idleReason_};
  return report_;
}

void QuestEngine::closeErrand(ErrandReport::State state, const std::string& reason) {
  npc_.close();
  cancelNav();
  hunt_.reset();
  active_.handIn().root = 0;
  errand_.reset();
  report_ = {state, reason};
  if (phase_ != Phase::Stopped) phase_ = Phase::Planning;
}

void QuestEngine::planErrand(const QuestView& v) {
  if (!v.host || !v.active || !errand_) return;
  active_.survey(v, hunt_.request() ? hunt_.request()->task : 0);
  allowCross_ = active_.crossing();
  if (phase_ == Phase::Idle && !active_.userDone()) return;
  if (findActive(*v.active, errand_->task)) errand_->seenActive = true;
  const game::TaskInfo* info = nullptr;
  for (const auto& t : c_.catalog)
    if (t.id == errand_->task) info = &t;
  auto step = errandStep(*errand_, info, v, active_.works());
  phase_ = phase_ == Phase::Hunting ? phase_ : Phase::Planning;
  switch (step.what) {
    case ErrandStep::What::Done: return closeErrand(ErrandReport::State::Done, "");
    case ErrandStep::What::Fail: return closeErrand(ErrandReport::State::Failed, step.reason);
    case ErrandStep::What::Wait: return hunt_.reset();
    case ErrandStep::What::Accept: {
      auto way = wayTo(c_, c_.npcSpawns, info->giverNpc, v);
      if (way.reason == kSearching) return;
      if (!way.reason.empty()) return closeErrand(ErrandReport::State::Failed, way.reason);
      return begin(errand_->task, info->giverNpc, Service::Accept, v, way.at);
    }
    case ErrandStep::What::Work:
      const auto* w = active_.next();
      if (const auto* q = w ? findActive(*v.active, w->task) : nullptr) work(*w, *q, v);
  }
}

// activeOnly: the active Tasks, nearest work first; no accept, and the final hand-in only with handIn.
void QuestEngine::planActive(const QuestView& v) {
  if (!v.host || !v.active) return;
  const auto& h = hunt_.request();
  active_.survey(v, h ? h->task : 0);
  allowCross_ = active_.crossing();
  const auto* w = active_.next();
  const auto* q = w ? findActive(*v.active, w->task) : nullptr;
  if (q) {
    if (phase_ == Phase::Idle && !active_.userDone()) return;
    return work(*w, *q, v);
  }
  hunt_.reset();
  if (phase_ != Phase::Idle && !active_.settled()) {
    phase_ = Phase::Planning;
    return;
  }
  auto reason = active_.rest();
  if (phase_ != Phase::Idle || idleReason_ != reason) bus_.emit(ev::QuestIdle{reason});
  idleReason_ = reason;
  phase_ = Phase::Idle;
}

void QuestEngine::huntTask(const game::ActiveQuest& q, const QuestView& v) {
  if (!v.host) return;
  auto nearest = [&](std::uint32_t tid, const std::vector<QuestPoint>& tried) {
    return nearestSpawn(c_, c_.mobSpawns, tid, v.host->position, allowCross_, tried, v.canFly);
  };
  auto r = hunt_.update(q, v, expOf(q.id), nearest);
  if (r == HuntTracker::Result::Hunting) {
    phase_ = Phase::Hunting;
    return;
  }
  hunt_.reset();
  task_ = q.id;
  refuse(q.id, r == HuntTracker::Result::Stalled ? "hunt_stalled" : "unreachable");
}

void QuestEngine::plan(const QuestView& v) {
  if (errand_) return planErrand(v);
  if (c_.activeOnly) return planActive(v);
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
    beginVisit(q, here);
    return true;
  }
  return false;
}

void QuestEngine::beginVisit(const game::ActiveQuest& q, const platform::Vec3& here) {
  hunt_.reset();
  task_ = q.id;
  name_ = q.name;
  npcTid_ = 0;
  site_ = q.sites.front();
  dest_ = {(site_.minX + site_.maxX) / 2, here.y, (site_.minZ + site_.maxZ) / 2};
  phase_ = Phase::Visiting;
  phaseMs_ = clock_.monoMs();
  lastMoveMs_ = 0;
  siteMs_ = -1;
  orders_.clear();
  cancelNav();
  bus_.emit(ev::QuestTargetChosen{q.id, q.name, "visit", 0, dest_.x, dest_.z, dist(here, dest_)});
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

void QuestEngine::navigate(const QuestView& v) {
  if (!v.host) return;
  const auto& here = v.host->position;
  bool fly = v.canFly && (c_.activeOnly || errand_) && dist(here, dest_) > c_.flyMinM;
  double height = fly ? std::max(here.y, dest_.y) + c_.flyHeightM : 0;
  c_.nav->go(dest_.x, dest_.z, "quest", here, fly, 0, height);
  if (fly) c_.nav->keepClear(c_.flyClearM), c_.nav->rideIfFaster(dest_.y);
  navUsed_ = true;
}

// Maybe on a roof, or behind something: away a few steps, then back to the NPC from there.
bool QuestEngine::steppingAside(const QuestView& v) {
  if (!aside_ || !v.host) return false;
  auto now = clock_.monoMs();
  if (now - phaseMs_ > c_.asideMs || game::distance2d(*aside_, v.host->position) <= c_.npcRangeM) {
    aside_.reset();
    phaseMs_ = progressMs_ = now;
    bestDist_ = dist(v.host->position, dest_);
    lastMoveMs_ = 0;
    return false;
  }
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    order(*aside_);
    lastMoveMs_ = now;
  }
  return true;
}

void QuestEngine::walk(const QuestView& v) {
  if (!v.host || steppingAside(v)) return;
  auto now = clock_.monoMs();
  if (dist(v.host->position, dest_) <= c_.npcRangeM) {
    const auto* npc = nearestNpc(v.npcs, npcTid_, v.host->position, 15);
    if (!npc) return refuse(task_, "npc_not_found");
    if (game::distance2d(npc->position, v.host->position) > c_.npcRangeM) {
      // coord_data's spot is approximate: walk to where the NPC really stands (services need ~5 m).
      dest_ = {npc->position.x, v.host->position.y, npc->position.z};
      if (now - lastMoveMs_ >= c_.moveReissueMs) {
        order({dest_.x, dest_.y, dest_.z});
        lastMoveMs_ = now;
      }
      return;
    }
    if (c_.nav && !c_.nav->afoot()) return;  // whether NPCs answer a rider is not known
    auto greeted = npc_.greet(v.host->position, npc->id);
    if (greeted == NpcService::Greet::Failed) return refuse(task_, "hello_failed");
    if (greeted == NpcService::Greet::Greeted) phase_ = Phase::Hello;
    return;
  }
  if (c_.nav && (navUsed_ || dist(v.host->position, dest_) > c_.navMinM)) {
    // Long trip: the Navigator walks it (legs, recovery ladder, advisor); the last metres are ours.
    auto& nav = *c_.nav;
    if (!navUsed_) navigate(v);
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
    order({dest_.x, dest_.y, dest_.z});
    lastMoveMs_ = now;
  }
}

void QuestEngine::serve(const QuestView& v) {
  if (!v.active) return;
  if (phase_ == Phase::Hello) {
    NpcRequest request = buy_;
    if (service_ != Service::Buy) request = {service_, task_};
    // The other steps may have closed on the way here: then this return may be the user's.
    if (service_ == Service::Return && (c_.activeOnly || errand_)) {
      auto choice = active_.returnChoice(v, task_);
      if (!choice) {
        npc_.close();
        phase_ = Phase::Planning;
        return;
      }
      request.choice = *choice;
    }
    auto sent = npc_.send(request);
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
      if (v.host && (c_.activeOnly || errand_)) {
        const auto& p = v.host->position;
        aside_ = platform::Vec3{p.x + static_cast<float>(c_.asideM), p.y, p.z + static_cast<float>(c_.asideM)};
        lastMoveMs_ = 0;
      }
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
    case Service::Learn:
    case Service::Hatch: break;  // not Auto Quest's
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
      order({p.x, p.y, p.z});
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
    order({dest_.x, dest_.y, dest_.z});
    lastMoveMs_ = now;
  }
}

void QuestEngine::order(const platform::Vec3& to) {
  exec_.moveTo(to);
  orders_.push_back(to);
  if (orders_.size() > 2) orders_.erase(orders_.begin());
}

void QuestEngine::yield(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  npc_.close();
  cancelNav();
  hunt_.reset();
  active_.userActed();
  idleReason_ = reason;
  phase_ = Phase::Idle;
}

void QuestEngine::dropTrip(const std::string& reason, bool toUser) {
  npc_.close();
  cancelNav();
  bus_.emit(ev::QuestTripDropped{phase_ == Phase::Hunting && hunt_.request() ? hunt_.request()->task : task_, reason});
  hunt_.reset();
  phase_ = Phase::Planning;
  if (toUser) yield("the user has the character");
}

// The Task may go (handed in, abandoned) and the user may take the character while we travel.
bool QuestEngine::tripStillValid(const QuestView& v) {
  if (!v.host || !v.active) return false;
  bool trip = phase_ == Phase::Walking || phase_ == Phase::Visiting;
  if (phase_ == Phase::Walking && service_ == Service::Return && !findActive(*v.active, task_)) {
    dropTrip("task_gone", false);
    return false;
  }
  if (!(c_.activeOnly || errand_) || !(trip || phase_ == Phase::Hunting)) {
    user_.reset();
    return true;
  }
  // Hunting: Auto Farm steers by itself, except on the Navigator's way to the spawn.
  bool nav = c_.nav && c_.nav->active();
  static const std::vector<platform::Vec3> kUnknown;
  const auto& orders = nav ? c_.nav->orders() : trip ? orders_ : kUnknown;
  auto sign = user_.tick(clock_.monoMs(), v.host->position, v.move, orders, v.farmJump || (c_.nav && c_.nav->jumping()));
  if (sign != UserWatch::Sign::None) {
    dropTrip(std::string("user_") + userSignName(sign), true);
    return false;
  }
  if (trip && clock_.monoMs() - surveyMs_ >= 1000) {  // what tcg status shows
    surveyMs_ = clock_.monoMs();
    active_.survey(v, 0);
  }
  return true;
}

void QuestEngine::tick(const QuestView& v) {
  if (phase_ == Phase::Stopped || paused_) return;
  if (!v.host || !v.character || !v.active || !v.finished) return;
  if (!tripStillValid(v)) return;
  switch (phase_) {
    case Phase::Walking: return walk(v);
    case Phase::Visiting: return visit(v);
    case Phase::Hello:
    case Phase::Serving: return serve(v);
    default: return plan(v);
  }
}

}  // namespace tcg::features
