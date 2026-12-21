#include "features/questing.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
double dist(const platform::Vec3& a, const QuestPoint& p) { return std::hypot(a.x - p.x, a.z - p.z); }

// Untranslated (CJK) or "N/A" names: event, exchange and disabled tasks of the Chinese data.
bool placeholderName(const std::string& n) {
  if (n.find("N/A") != std::string::npos) return true;
  if (n.find("Troca") != std::string::npos) return true;  // item exchanges (Troca/Trocar), mostly at the mailbox
  return std::any_of(n.begin(), n.end(), [](char c) {
    auto b = static_cast<unsigned char>(c);
    return b >= 0xE4 && b <= 0xE9;  // UTF-8 lead bytes of U+4E00..U+9FFF
  });
}

const game::ActiveQuest* findActive(const std::vector<game::ActiveQuest>& list, std::uint32_t id) {
  auto it = std::find_if(list.begin(), list.end(), [&](const game::ActiveQuest& q) { return q.id == id; });
  return it == list.end() ? nullptr : &*it;
}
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
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {}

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
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
  bus_.emit(ev::QuestStopped{reason, accepted_, delivered_});
}

nlohmann::json QuestEngine::status() const {
  nlohmann::json j{{"phase", phaseName(phase_)}, {"task", task_},           {"npc_tid", npcTid_},
                   {"accepted", accepted_},      {"delivered", delivered_}, {"refused", refused_}};
  if (hunt_) j["hunt"] = {{"task", hunt_->task}, {"x", hunt_->x}, {"z", hunt_->z}, {"tids", hunt_->tids}};
  if (phase_ == Phase::Idle) j["idle"] = idleReason_;
  return j;
}

namespace {
int countOf(std::uint32_t tid, const std::vector<game::InventoryItem>& items) {
  int have = 0;
  for (const auto& it : items)
    if (it.tid == tid) have += it.count;
  return have;
}
bool objectiveDone(const game::QuestMonster& m, const std::vector<game::InventoryItem>* items) {
  if (!m.dropItem) return m.wanted > 0 && m.killed >= m.wanted;
  return items && countOf(m.dropItem, *items) >= std::max(m.dropWanted, 1);
}
// First item required to accept `t` that is missing, and how many units are missing.
int missingNeeded(const game::TaskInfo& t, const std::vector<game::InventoryItem>* items, std::uint32_t& tid) {
  for (const auto& need : t.needed) {
    int have = items ? countOf(need.tid, *items) : 0;
    int want = std::max(need.count, 1);
    if (have < want) {
      tid = need.tid;
      return want - have;
    }
  }
  return 0;
}
}  // namespace

bool QuestEngine::complete(const game::ActiveQuest& q, const std::vector<game::InventoryItem>* items, std::int64_t nowUnix) {
  if (q.method == 3) return true;  // talk: done by talking to the deliver NPC
  if (q.method == 5)               // wait: 0x6061e0, accept_time + wait_seconds < now (wait 0 = no wait)
    return q.waitSeconds <= 0 || (q.acceptTime > 0 && nowUnix >= q.acceptTime + q.waitSeconds);
  if (q.method == 2)
    return items && !q.items.empty() && std::all_of(q.items.begin(), q.items.end(), [&](const auto& w) {
             return countOf(w.tid, *items) >= std::max(w.count, 1);
           });
  if (q.method != 1 || q.monsters.empty()) return false;
  return std::all_of(q.monsters.begin(), q.monsters.end(), [&](const auto& m) { return objectiveDone(m, items); });
}

nlohmann::json QuestEngine::skips() const {
  nlohmann::json j = nlohmann::json::object();
  auto mono = clock_.monoMs(), wall = clock_.epochMs();
  for (const auto& [task, until] : skipUntil_)
    if (until > mono || refusalsOf_.contains(task)) {  // refusal counts outlive the skip (backoff)
      auto n = refusalsOf_.find(task);
      j[std::to_string(task)] = {{"until", wall + (until - mono)}, {"refusals", n == refusalsOf_.end() ? 0 : n->second}};
    }
  return j;
}

void QuestEngine::restoreSkips(const nlohmann::json& j) {
  if (!j.is_object()) return;
  auto mono = clock_.monoMs(), wall = clock_.epochMs();
  for (const auto& [k, v] : j.items()) {
    auto task = static_cast<std::uint32_t>(std::stoul(k));
    auto until = v.is_object() ? v.value("until", std::int64_t{0}) : v.is_number_integer() ? v.get<std::int64_t>() : 0;
    if (v.is_object()) refusalsOf_[task] = v.value("refusals", 0);
    if (until > wall) skipUntil_[task] = mono + (until - wall);
  }
}

bool QuestEngine::skipped(std::uint32_t task) const {
  auto it = skipUntil_.find(task);
  return it != skipUntil_.end() && it->second > clock_.monoMs();
}

void QuestEngine::closeDialog() {
  // The NPC hello opens Win_NPC; while it is open the character does not move.
  exec_.dialogCommand(kNpcDialog, "IDCANCEL");
}

void QuestEngine::refuse(std::uint32_t task, const std::string& reason) {
  if (phase_ == Phase::Hello || phase_ == Phase::Serving) closeDialog();
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
  bool far = reason == "unreachable" || reason == "stuck" || reason == "hunt_stalled";
  // Repeated refusals of the same task (time-of-day or unknown prerequisites) back off: x2 each, up to 24 h.
  int n = std::min(++refusalsOf_[task], 5);
  auto base = far ? c_.unreachableSkipMs : c_.refuseSkipMs;
  // A finished task is worth a lot: a blocked walk to its deliverer (mobs on the way) is retried soon.
  if (service_ == Service::Return && task == task_ && (reason == "stuck" || reason == "unreachable")) base = c_.deliverRetryMs;
  skipUntil_[task] = clock_.monoMs() + std::min<std::int64_t>(base << (n - 1), 24 * 3600'000LL);
  ++refused_;
  bus_.emit(ev::QuestRefused{task, reason});
  phase_ = Phase::Planning;
}

std::optional<QuestPoint> QuestEngine::nearestSpawn(std::uint32_t tid, const platform::Vec3& from,
                                                    const std::unordered_map<std::uint32_t, std::vector<QuestPoint>>& m,
                                                    const std::vector<QuestPoint>& tried) const {
  auto it = m.find(tid);
  if (it == m.end()) return std::nullopt;
  std::optional<QuestPoint> best;
  QuestPoint here{from.x, from.y, from.z};
  auto isTried = [&](const QuestPoint& p) {
    return std::any_of(tried.begin(), tried.end(),
                       [&](const QuestPoint& t) { return std::hypot(p.x - t.x, p.z - t.z) <= c_.huntRadiusM; });
  };
  for (const auto& p : it->second) {
    if (best && dist(from, p) >= dist(from, *best)) continue;
    if (isTried(p)) continue;
    if (c_.reachable && !c_.reachable(here, p)) continue;
    best = p;
  }
  if (best || !allowCross_ || !c_.crossable) return best;
  std::vector<QuestPoint> far;
  for (const auto& p : it->second)
    if (dist(from, p) <= c_.giverMaxDistM && !isTried(p)) far.push_back(p);
  std::sort(far.begin(), far.end(), [&](const auto& a, const auto& b) { return dist(from, a) < dist(from, b); });
  for (std::size_t i = 0; i < far.size() && i < 3; ++i)  // route searches are slow: the nearest few
    if (c_.crossable(here, far[i])) return far[i];
  return best;
}

void QuestEngine::begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v) {
  if (!v.host || !v.active) return;
  auto p = nearestSpawn(npc, v.host->position, c_.npcSpawns);
  if (!p) return;
  task_ = task;
  npcTid_ = npc;
  npcId_ = 0;
  service_ = s;
  dest_ = *p;
  phase_ = Phase::Walking;
  phaseMs_ = clock_.monoMs();
  lastMoveMs_ = 0;
  standMs_ = -1;
  serviceTry_ = 0;
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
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

std::string QuestEngine::kindFilter(const game::TaskInfo& t, int level) const {
  if (!c_.methods.contains(t.method)) return "method";
  if (t.method == 1 && t.monsterCount <= 0) return "no_monsters";
  if (t.timeLimitS > 0) return "timed";
  if (t.teamMembers > 0) return "party";
  for (auto tid : t.monsterTids) {
    auto r = c_.monsterRank.find(tid);
    auto lv = c_.monsterLevel.find(tid);
    if (lv != c_.monsterLevel.end() && lv->second > level + c_.monsterMaxAbove) return "monster_level";
    if (r == c_.monsterRank.end()) continue;
    if (r->second == game::MonsterRank::Boss) return "boss";
    if (r->second == game::MonsterRank::Elite && lv != c_.monsterLevel.end() && lv->second > level + c_.eliteMaxAbove)
      return "elite";
  }
  // Items only from the accept itself: where any other comes from is not known (re/notes/quests.md).
  auto given = [&](const std::vector<game::QuestItem>& items) {
    return !items.empty() && std::all_of(items.begin(), items.end(), [&](const auto& w) {
      return std::any_of(t.given.begin(), t.given.end(), [&](const auto& g) { return g.tid == w.tid && g.count >= w.count; });
    });
  };
  if (t.method == 2 && !given(t.items)) return "item_source";
  if (t.method == 0) {
    if (t.steps.empty()) return "method";
    bool leaf = false;
    for (const auto& s : t.steps) {
      if (s.timeLimitS > 0) return "timed";
      if (s.method == 0) continue;  // nested container already flattened into its leaves
      leaf = true;
      bool ok = (s.method == 1 && !s.monsterTids.empty()) || (s.method == 2 && s.deliverNpc && given(s.items)) ||
                (s.method == 3 && s.deliverNpc) || (s.method == 4 && s.site && s.siteMap == 1) || (s.method == 5 && s.deliverNpc);
      if (!ok) return "step_method";
      if (s.deliverNpc && !c_.npcSpawns.contains(s.deliverNpc)) return "step_npc";
      for (auto tid : s.monsterTids)
        if (!c_.mobSpawns.contains(tid)) return "step_monster";
    }
    if (!leaf) return "step_method";
  }
  if (factsLoaded_ && t.exp <= 0) return "no_exp";
  return "";
}

double QuestEngine::spawnDistance(std::uint32_t tid, const platform::Vec3& from) const {
  auto p = nearestSpawn(tid, from, c_.npcSpawns);
  if (!p) p = nearestSpawn(tid, from, c_.mobSpawns);
  return p ? dist(from, *p) : -1.0;
}

nlohmann::json QuestEngine::refusalHistory() const {
  nlohmann::json j = nlohmann::json::object();
  for (const auto& [task, n] : refusalsOf_) j[std::to_string(task)] = n;
  return j;
}

namespace {
bool premisesMet(const game::TaskInfo& t, const std::set<std::uint32_t>& finished) {
  return std::all_of(t.premises.begin(), t.premises.end(), [&](auto id) { return finished.contains(id); });
}
}  // namespace

std::vector<const game::TaskInfo*> QuestEngine::candidates(const QuestView& v) const {
  std::vector<std::pair<double, const game::TaskInfo*>> out;
  if (!v.character || !v.host || !v.finished || !v.active) return {};
  const auto& me = *v.character;
  const auto& here = v.host->position;
  for (const auto& t : c_.catalog) {
    if (c_.excludedRoots.contains(t.id)) continue;
    if (!t.giverNpc || skipped(t.id) || placeholderName(t.name) || !kindFilter(t, me.level).empty()) continue;
    if (t.levelMin > me.level + c_.maxQuestLevelAbove || (t.levelMax > 0 && me.level > t.levelMax)) continue;
    if (v.finished->contains(t.id) || findActive(*v.active, t.id) || !premisesMet(t, *v.finished)) continue;
    std::uint32_t missingTid = 0;
    if (missingNeeded(t, v.items ? &*v.items : nullptr, missingTid) > 0 && !c_.shopOffers.contains(missingTid)) continue;
    auto p = nearestSpawn(t.giverNpc, here, c_.npcSpawns);
    if (!p) continue;
    double d = dist(here, *p);
    if (d <= c_.giverMaxDistM) out.emplace_back(d, &t);
  }
  std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.second->exp != b.second->exp ? a.second->exp > b.second->exp : a.first < b.first;
  });
  std::vector<const game::TaskInfo*> r;
  for (auto& [d, t] : out) r.push_back(t);
  return r;
}

nlohmann::json QuestEngine::rejections(const QuestView& v) const {
  nlohmann::json out = nlohmann::json::object();
  if (!v.character || !v.host || !v.finished || !v.active) return out;
  const auto& me = *v.character;
  std::vector<const game::TaskInfo*> byExp;
  for (const auto& t : c_.catalog) byExp.push_back(&t);
  std::stable_sort(byExp.begin(), byExp.end(), [](const auto* a, const auto* b) { return a->exp > b->exp; });
  auto add = [&](const std::string& why, std::uint32_t id) {
    auto& e = out[why];
    if (e.is_null()) e = {{"count", 0}, {"ids", nlohmann::json::array()}};
    e["count"] = e["count"].get<int>() + 1;
    if (e["ids"].size() < 8) e["ids"].push_back(id);
  };
  for (const auto* tp : byExp) {
    const auto& t = *tp;
    if (!t.giverNpc || placeholderName(t.name) || c_.excludedRoots.contains(t.id)) continue;
    if (t.levelMin > me.level + c_.maxQuestLevelAbove || (t.levelMax > 0 && me.level > t.levelMax)) continue;
    if (t.levelMin + 15 < me.level) continue;  // long outgrown: noise
    if (v.finished->contains(t.id)) {
      add("finished", t.id);
      continue;
    }
    if (findActive(*v.active, t.id)) {
      add("active", t.id);
      continue;
    }
    if (skipped(t.id)) {
      add("skipped", t.id);
      continue;
    }
    if (!premisesMet(t, *v.finished)) {
      add("prerequisite", t.id);
      continue;
    }
    if (auto k = kindFilter(t, me.level); !k.empty()) {
      add(k + (k == "method" ? ":" + std::to_string(t.method) : ""), t.id);
      continue;
    }
    std::uint32_t missingTid = 0;
    if (missingNeeded(t, v.items ? &*v.items : nullptr, missingTid) > 0 && !c_.shopOffers.contains(missingTid)) {
      add("missing_item", t.id);
      continue;
    }
    auto p = nearestSpawn(t.giverNpc, v.host->position, c_.npcSpawns);
    if (!p) {
      add(c_.npcSpawns.contains(t.giverNpc) ? "giver_other_island" : "giver_unknown", t.id);
      continue;
    }
    if (dist(v.host->position, *p) > c_.giverMaxDistM)
      add("giver_far", t.id);
    else
      add("candidate", t.id);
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
  const auto& here = v.host->position;
  const auto nowUnix = clock_.epochMs() / 1000;
  auto reach = [&](std::uint32_t npc) {
    auto p = nearestSpawn(npc, here, c_.npcSpawns);
    return p && dist(here, *p) <= c_.giverMaxDistM;
  };
  // A hunted task the server closed on its own (no deliver NPC): count it.
  if (hunt_ && v.finished->contains(hunt_->task) && !findActive(*v.active, hunt_->task)) {
    ++delivered_;
    bus_.emit(ev::QuestDelivered{hunt_->task, "", 0});
    hunt_.reset();
  }
  // The most exp first, among deliveries and among hunts.
  // Tasks of another activity (TK roots and every step under them) are left alone.
  std::vector<game::ActiveQuest> byExp;
  const auto& all = *v.active;
  for (std::size_t i = 0; i < all.size(); ++i) {
    bool off = false;
    for (int j = static_cast<int>(i), guard = 0; j >= 0 && static_cast<std::size_t>(j) < all.size() && guard < 8; ++guard) {
      if (c_.excludedRoots.contains(all[static_cast<std::size_t>(j)].id)) off = true;
      j = all[static_cast<std::size_t>(j)].parent;
    }
    if (!off) byExp.push_back(all[i]);
  }
  std::stable_sort(byExp.begin(), byExp.end(), [&](const auto& a, const auto& b) { return expOf(a.id) > expOf(b.id); });
  // 1. deliver
  for (const auto& q : byExp) {
    if (allowCross_ && expOf(q.id) < c_.crossMinExp) continue;  // not worth a crossing
    if (q.child >= 0 || !q.deliverNpc || skipped(q.id) || !reach(q.deliverNpc)) continue;
    if (!complete(q, v.items ? &*v.items : nullptr, nowUnix)) continue;
    begin(q.id, q.deliverNpc, Service::Return, v);
    return true;
  }
  // A finished step without a deliverer closes by itself: wait for what comes next.
  for (const auto& q : byExp) {
    if (q.child >= 0 || q.parent < 0 || q.deliverNpc || !complete(q, v.items ? &*v.items : nullptr, nowUnix)) continue;
    if (closing_ != q.id) closing_ = q.id, closingMs_ = clock_.monoMs();
    if (clock_.monoMs() - closingMs_ > c_.closeWaitMs) continue;
    hunt_.reset();
    phase_ = Phase::Planning;
    return true;
  }
  // Places to stand in.
  for (const auto& q : byExp) {
    if (q.method != 4 || q.child >= 0 || q.sites.empty() || q.siteMap != 1 || skipped(q.id)) continue;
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
    standMs_ = -1;
    if (c_.nav && navUsed_) c_.nav->cancel();
    navUsed_ = false;
    bus_.emit(ev::QuestTargetChosen{q.id, q.name, "visit", 0, centre.x, centre.z, dist(here, centre)});
    return true;
  }
  // 2. hunt
  for (const auto& q : byExp) {
    if (q.method != 1 || q.monsters.empty() || skipped(q.id) || complete(q, v.items ? &*v.items : nullptr, nowUnix)) continue;
    std::optional<QuestPoint> best;
    HuntRequest h{q.id, 0, 0, c_.huntRadiusM, {}};
    // Only what is still missing: each finished objective moves the hunt to the next monster.
    for (const auto& m : q.monsters)
      if (!objectiveDone(m, v.items ? &*v.items : nullptr)) h.tids.insert(m.tid);
    bool same = hunt_ && hunt_->task == q.id && hunt_->tids == h.tids;  // keep it while the character moves around
    if (!same) huntTried_.clear(), huntGroundMs_ = -1;
    auto nearest = [&] {
      std::optional<QuestPoint> out;
      for (auto tid : h.tids) {
        auto p = nearestSpawn(tid, here, c_.mobSpawns, huntTried_);
        if (p && (!out || dist(here, *p) < dist(here, *out))) out = p;
      }
      return out;
    };
    if (same) {
      best = QuestPoint{static_cast<float>(hunt_->x), 0, static_cast<float>(hunt_->z)};
      auto t = clock_.monoMs();
      if (huntGroundMs_ < 0 && dist(here, *best) <= c_.huntRadiusM) huntGroundMs_ = t;
      if (huntGroundMs_ >= 0 && t - std::max(huntGroundMs_, huntProgressMs_) > c_.huntRotateMs) {
        huntTried_.push_back(*best);
        auto next = nearest();
        if (!next) {  // all tried: start over
          huntTried_ = {*best};
          next = nearest();
        }
        if (next && dist(here, *next) <= c_.giverMaxDistM) best = next, same = false;
        huntGroundMs_ = same ? t : -1;
      }
    } else {
      best = nearest();
    }
    if (!best || (!same && dist(here, *best) > c_.giverMaxDistM)) continue;
    h.x = best->x;
    h.z = best->z;
    if (same) h = *hunt_;
    int progress = 0;
    for (const auto& m : q.monsters) {
      progress += m.killed;
      if (m.dropItem && v.items)
        for (const auto& it : *v.items)
          if (it.tid == m.dropItem) progress += it.count;
    }
    auto now = clock_.monoMs();
    if (!hunt_ || hunt_->task != q.id) {
      huntStartMs_ = now;
      huntArrived_ = false;
    }
    if (!huntArrived_ && dist(here, {static_cast<float>(h.x), 0, static_cast<float>(h.z)}) <= h.radiusM) {
      huntArrived_ = true;  // the wait counts from here, not from the start of the trip
      huntProgressMs_ = now;
    }
    auto wait = std::clamp(static_cast<std::int64_t>(expOf(q.id) / c_.waitExpPerMin * 60'000), c_.huntStallMs,
                           std::max(c_.huntStallMs, c_.huntStallMaxMs));
    bool stalled = huntArrived_ ? now - huntProgressMs_ > wait : now - huntStartMs_ > c_.navTimeoutMs;
    if (!hunt_ || hunt_->task != q.id || progress != huntProgress_) {
      huntProgress_ = progress;
      huntProgressMs_ = now;
      huntTried_.clear();
    } else if (stalled) {
      hunt_.reset();
      huntProgress_ = -1;
      task_ = q.id;
      refuse(q.id, huntArrived_ ? "hunt_stalled" : "unreachable");
      return true;
    }
    if (!hunt_ || !(*hunt_ == h)) {
      std::string tids;
      for (auto t : h.tids) tids += (tids.empty() ? "" : ",") + std::to_string(t);
      bus_.emit(ev::QuestHunting{q.id, tids, h.x, h.z});
    }
    hunt_ = h;
    phase_ = Phase::Hunting;
    return true;
  }
  hunt_.reset();
  // 3. accept: the planner's order when there is one, else the most exp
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
    buyItem_ = missingTid;
    buyIndex_ = static_cast<std::uint32_t>(offer->second.index);
    buyCount_ = missing;
    buyBefore_ = v.items ? countOf(missingTid, *v.items) : 0;
    return true;
  }
  begin(pick->id, pick->giverNpc, Service::Accept, v);
  return true;
}

void QuestEngine::walk(const QuestView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  if (dist(v.host->position, dest_) <= c_.npcRangeM) {
    const game::ServiceNpc* npc = nullptr;
    if (v.npcs)
      for (const auto& n : *v.npcs)
        if (n.tid == npcTid_ &&
            (!npc || game::distance2d(n.position, v.host->position) < game::distance2d(npc->position, v.host->position)))
          npc = &n;
    if (!npc || game::distance2d(npc->position, v.host->position) > 15) return refuse(task_, "npc_not_found");
    if (game::distance2d(npc->position, v.host->position) > c_.npcRangeM) {
      // coord_data's spot is approximate: walk to where the NPC really stands (services need ~5 m).
      dest_ = {npc->position.x, v.host->position.y, npc->position.z};
      if (now - lastMoveMs_ >= c_.moveReissueMs) {
        exec_.moveTo({dest_.x, dest_.y, dest_.z});
        lastMoveMs_ = now;
      }
      return;
    }
    if (standMs_ < 0 || game::distance2d(v.host->position, standPos_) > 0.2) {
      standPos_ = v.host->position;
      standMs_ = now;
    }
    if (now - standMs_ < c_.settleMs) return;
    npcId_ = npc->id;
    ++serviceTry_;
    if (!exec_.npcHello(npcId_)) return refuse(task_, "hello_failed");
    phase_ = Phase::Hello;
    phaseMs_ = now;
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
  auto now = clock_.monoMs();
  if (phase_ == Phase::Hello) {
    if (now - phaseMs_ < c_.helloGapMs) return;
    bool ok = service_ == Service::Accept   ? exec_.taskAccept(task_)
              : service_ == Service::Return ? exec_.taskReturn(task_, 0)
                                            : exec_.npcBuy(buyItem_, static_cast<int>(buyIndex_), buyCount_);
    if (!ok) return refuse(task_, "send_failed");
    phase_ = Phase::Serving;
    sentMs_ = now;
    return;
  }
  if (service_ == Service::Buy) {
    if (v.items && countOf(buyItem_, *v.items) >= buyBefore_ + buyCount_) {
      bus_.emit(ev::QuestBought{task_, buyItem_, buyCount_, npcTid_});
      closeDialog();
      phase_ = Phase::Planning;
      return;
    }
    if (now - sentMs_ > c_.replyTimeoutMs) {
      if (serviceTry_ < c_.serviceTries) {
        closeDialog();
        standMs_ = -1;
        phase_ = Phase::Walking;
        phaseMs_ = progressMs_ = now;
        return;
      }
      refuse(task_, "buy_failed");
    }
    return;
  }
  bool active = findActive(*v.active, task_) != nullptr;
  const std::string& name = name_;
  if (service_ == Service::Accept && active) {
    ++accepted_;
    bus_.emit(ev::QuestAccepted{task_, name, npcTid_});
    closeDialog();
    phase_ = Phase::Planning;
  } else if (service_ == Service::Return && !active) {
    ++delivered_;
    bus_.emit(ev::QuestDelivered{task_, name, npcTid_});
    closeDialog();
    phase_ = Phase::Planning;
  } else if (now - sentMs_ > c_.replyTimeoutMs) {
    if (serviceTry_ < c_.serviceTries) {  // no answer: talk again, standing still
      closeDialog();
      standMs_ = -1;
      phase_ = Phase::Walking;
      phaseMs_ = progressMs_ = now;
      return;
    }
    refuse(task_, service_ == Service::Accept ? "accept_refused" : "return_refused");
  }
}

void QuestEngine::visit(const QuestView& v) {
  if (!v.host || !v.active) return;
  auto now = clock_.monoMs();
  const auto& p = v.host->position;
  if (!findActive(*v.active, task_)) {  // closed: the next step, or the whole task
    if (c_.nav && navUsed_) c_.nav->cancel();
    navUsed_ = false;
    phase_ = Phase::Planning;
    return;
  }
  // A little inside the box, so that a step back does not leave it.
  auto within = [](float v0, float lo, float hi) {
    float in = std::min(3.0F, (hi - lo) / 4);
    return v0 >= lo + in && v0 <= hi - in;
  };
  if (within(p.x, site_.minX, site_.maxX) && within(p.z, site_.minZ, site_.maxZ)) {
    if (standMs_ < 0) {
      standMs_ = now;
      if (c_.nav && navUsed_) c_.nav->cancel();
      navUsed_ = false;
      exec_.moveTo({p.x, p.y, p.z});
    }
    if (now - standMs_ > c_.siteWaitMs) refuse(task_, "site_ignored");
    return;
  }
  standMs_ = -1;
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
