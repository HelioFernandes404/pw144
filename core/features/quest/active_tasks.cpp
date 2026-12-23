#include "features/quest/active_tasks.h"

#include "features/quest/rules.h"
#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;
using State = ActiveWork::State;

namespace {

constexpr std::int64_t kSettleMs = 5000;  // a step closed and the next one is not in the list yet
constexpr double kUserMoveM = 1.0;

std::size_t rootOf(const std::vector<game::ActiveQuest>& all, std::size_t i) {
  for (int guard = 0; guard < 8 && all[i].parent >= 0 && static_cast<std::size_t>(all[i].parent) < all.size(); ++guard)
    i = static_cast<std::size_t>(all[i].parent);
  return i;
}

// "^ffffffName": the Client's colour prefix.
std::string plainName(const std::string& n) { return n.size() > 7 && n[0] == '^' ? n.substr(7) : n; }

ActiveWork block(ActiveWork w, std::string reason) {
  w.state = State::Blocked;
  w.reason = std::move(reason);
  return w;
}

// Out of reach on foot; or nobody knows yet.
std::string noWay(const QuestConfig& c) { return c.crossable && c.deciding && c.deciding() ? kSearching : "unreachable"; }

// A box around the whole world (step 1856, a system message): there is no place to go to.
bool anywhere(const game::QuestSite& b) { return b.maxX - b.minX > 8192 && b.maxZ - b.minZ > 8192; }

QuestPoint pointOf(const platform::Vec3& p) { return {p.x, p.y, p.z}; }

// Nearest spawn of any of `tids`, reachable or not.
void aim(ActiveWork& w, const SpawnMap& spawns, const std::vector<std::uint32_t>& tids, const platform::Vec3& here) {
  double best = -1;
  for (auto tid : tids) {
    auto it = spawns.find(tid);
    if (it == spawns.end()) continue;
    for (const auto& p : it->second)
      if (double d = distanceTo(here, p); best < 0 || d < best) best = d, w.tid = tid, w.at = p;
  }
}

// Goes to the nearest spawn of any of `tids`, or says why it cannot.
// Wings reach every spawn, without a teleport.
ActiveWork go(ActiveWork w, State state, const QuestConfig& c, const SpawnMap& spawns, const std::vector<std::uint32_t>& tids,
              const platform::Vec3& here, bool cross, bool fly = false) {
  if (!tids.empty()) w.tid = tids.front();
  aim(w, spawns, tids, here);
  bool known = false;
  for (auto tid : tids) {
    known = known || spawns.contains(tid);
    auto p = fly ? std::nullopt : nearestSpawn(c, spawns, tid, here, cross);
    if (!p) continue;
    double d = distanceTo(here, *p);
    if (w.distanceM < 0 || d < w.distanceM) w.distanceM = d, w.tid = tid, w.at = *p;
  }
  if (!known) return block(std::move(w), state == State::Talk ? "npc_unknown" : "spawn_unknown");
  if (fly) w.distanceM = distanceTo(here, w.at);
  if (!fly && c.activeOnly && c.teleportRoute) w.teleport = c.teleportRoute(pointOf(here), w.at);
  if (w.teleport) return block(std::move(w), "needs_teleport");
  if (w.distanceM < 0) return block(std::move(w), noWay(c));
  if (w.distanceM > c.giverMaxDistM) return block(std::move(w), "far");
  w.state = state;
  return w;
}

ActiveWork hunting(ActiveWork w, const QuestConfig& c, const QuestView& v, const game::ActiveQuest& q, bool cross) {
  if (!v.host || !v.character) return w;
  std::vector<std::uint32_t> tids;
  for (const auto& m : q.monsters) {
    if (objectiveDone(m, v.items ? &*v.items : nullptr)) continue;
    if (auto why = monsterFilter(c, m.tid, v.character->level); !why.empty()) return block(std::move(w), why);
    tids.push_back(m.tid);
  }
  if (tids.empty()) return block(std::move(w), "no_monsters");
  return go(std::move(w), State::Hunt, c, c.mobSpawns, tids, v.host->position, cross, v.canFly);
}

ActiveWork visiting(ActiveWork w, const QuestConfig& c, const QuestView& v, const game::ActiveQuest& q, bool cross) {
  if (!v.host) return w;
  if (q.sites.empty() || anywhere(q.sites.front())) return block(std::move(w), "no_site");
  if (q.siteMap != 1) return block(std::move(w), "other_map");
  const auto& b = q.sites.front();
  const auto& p = v.host->position;
  QuestPoint here{p.x, p.y, p.z}, centre{(b.minX + b.maxX) / 2, p.y, (b.minZ + b.maxZ) / 2};
  w.at = centre;
  if (c.activeOnly && c.teleportRoute) w.teleport = c.teleportRoute(here, centre);
  if (w.teleport) return block(std::move(w), "needs_teleport");
  if (c.reachable && !c.reachable(here, centre) && !(cross && c.crossable && c.crossable(here, centre)))
    return block(std::move(w), noWay(c));
  w.distanceM = distanceTo(p, centre);
  if (w.distanceM > c.giverMaxDistM) return block(std::move(w), "far");
  w.state = State::Visit;
  return w;
}

}  // namespace

Way wayTo(const QuestConfig& c, const SpawnMap& spawns, std::uint32_t tid, const QuestView& v) {
  if (!v.host) return {{}, "unreadable", {}};
  auto w = go({}, State::Talk, c, spawns, {tid}, v.host->position, true, v.canFly);
  return {w.at, w.state == State::Blocked ? w.reason : "", w.teleport};
}

const char* activeStateName(State s) {
  switch (s) {
    case State::Hunt: return "hunt";
    case State::Talk: return "talk";
    case State::Visit: return "visit";
    case State::HandIn: return "hand_in";
    case State::Closing: return "closing";
    case State::Waiting: return "waiting";
    case State::Ready: return "ready";
    case State::Blocked: return "blocked";
  }
  return "?";
}

Closes closesOnReturn(const std::vector<game::ActiveQuest>& all, std::size_t index) {
  for (int guard = 0; guard < 8 && index < all.size(); ++guard) {
    const auto& q = all[index];
    if (q.parent < 0) return Closes::Root;
    auto up = static_cast<std::size_t>(q.parent);
    if (up >= all.size() || !q.flow.known || !all[up].flow.known) return Closes::Unknown;
    const auto& parent = all[up].flow;
    if (!q.flow.closesParent) {
      if (parent.sequential && q.flow.hasNext) return Closes::Step;
      for (std::size_t j = 0; j < all.size(); ++j)
        if (j != index && all[j].parent == q.parent) return Closes::Step;  // the parent waits for this one too
    }
    if (parent.returned) return Closes::Step;  // the parent stays, finished, until its own return
    index = up;
  }
  return Closes::Unknown;
}

std::optional<std::uint32_t> rewardChoice(const std::vector<game::ActiveQuest>& all, std::size_t index, const HandInRules& rules,
                                          std::string& why) {
  if (index >= all.size()) return std::nullopt;
  const auto& q = all[index];
  // A container closing with this return may have choices of its own: what the server takes is not known.
  if (closesOnReturn(all, index) == Closes::Root)
    for (int p = q.parent, guard = 0; p >= 0 && static_cast<std::size_t>(p) < all.size() && guard < 8; ++guard) {
      const auto& up = all[static_cast<std::size_t>(p)];
      if (up.choices.size() > 1) {
        why = "choice_unknown";
        return std::nullopt;
      }
      p = up.parent;
    }
  if (q.choices.size() < 2) return 0;
  for (auto id : {q.id, all[rootOf(all, index)].id})
    if (auto it = rules.choices.find(id); it != rules.choices.end() && it->second < q.choices.size()) return it->second;
  why = "needs_choice";
  return std::nullopt;
}

ActiveWork activeWork(const QuestConfig& c, const QuestView& v, std::size_t index, bool cross, std::int64_t nowUnix,
                      const HandInRules& rules) {
  ActiveWork w;
  if (!v.active || !v.host || index >= v.active->size()) return w;
  const auto& all = *v.active;
  const auto& q = all[index];
  const auto& root = all[rootOf(all, index)];
  w.task = q.id;
  w.root = root.id;
  w.name = plainName(root.name);
  if (c.excludedRoots.contains(root.id)) return block(std::move(w), "tk");
  const auto* items = v.items ? &*v.items : nullptr;
  // A container without active steps has done them all.
  if (q.method == 0 ? q.deliverNpc != 0 : questComplete(q, items, nowUnix)) {
    if (!q.deliverNpc) {
      w.state = State::Closing;
      return w;
    }
    auto closes = closesOnReturn(all, index);
    bool ours = closes == Closes::Step || rules.root == root.id || (rules.automatic && closes == Closes::Root);
    std::string why = closes == Closes::Unknown ? "last_step_unknown" : "";
    if (ours && rewardChoice(all, index, rules, why))
      return go(std::move(w), closes == Closes::Step ? State::Talk : State::HandIn, c, c.npcSpawns, {q.deliverNpc},
                v.host->position, cross, v.canFly);
    w.state = State::Ready;
    aim(w, c.npcSpawns, {q.deliverNpc}, v.host->position);
    if (w.tid) w.distanceM = distanceTo(v.host->position, w.at);
    w.tid = q.deliverNpc;
    w.reason = why;
    if (why == "needs_choice") w.choices = q.choices;
    return w;
  }
  switch (q.method) {
    case 0: w.state = State::Closing; return w;  // between two steps
    case 1: return hunting(std::move(w), c, v, q, cross);
    case 2: return block(std::move(w), "item_source");
    case 4: return visiting(std::move(w), c, v, q, cross);
    case 5: w.state = State::Waiting; return w;
    default: return block(std::move(w), "method:" + std::to_string(q.method));
  }
}

void ActiveTasks::reset() {
  works_.clear();
  closingMs_.clear();
  current_ = 0;
  nothingMs_ = -1;
  announced_ = cross_ = false;
  ids_.clear();
}

void ActiveTasks::watchUser(const QuestView& v) {
  if (!v.active || !v.host) return;
  std::set<std::uint32_t> ids;
  for (const auto& q : *v.active) ids.insert(q.id);
  const auto& p = v.host->position;
  if (ids == ids_ && std::hypot(p.x - at_.x, p.z - at_.z) <= kUserMoveM) return;
  ids_ = std::move(ids);
  at_ = p;
  userMs_ = clock_.monoMs();
}

// What the entry alone does not say: the hunt in progress, earlier refusals, a step that never closes.
void ActiveTasks::overlay(ActiveWork& w, std::uint32_t hunted) {
  // Fighting moves the character to spots the movemap does not connect: the hunt goes on.
  if (hunted == w.task && w.state == State::Blocked &&
      (w.reason == "unreachable" || w.reason == kSearching || w.reason == "far")) {
    w.state = State::Hunt;
    w.reason.clear();
    w.distanceM = 0;
  }
  bool asked = handIn_.root != 0 && w.root == handIn_.root;
  if (w.workable() && !asked && !only_.empty() && !only_.contains(w.root) && !only_.contains(w.task))
    w = block(std::move(w), "not_selected");
  if (w.workable() && refusals_.skipped(w.task)) {
    auto why = "skipped:" + refusals_.reason(w.task);
    w = block(std::move(w), why);
  }
  if (w.state != State::Closing) {
    closingMs_.erase(w.task);
  } else if (clock_.monoMs() - closingMs_.try_emplace(w.task, clock_.monoMs()).first->second > c_.closeWaitMs) {
    w = block(std::move(w), "not_closing");
  }
}

void ActiveTasks::survey(const QuestView& v, std::uint32_t hunted) {
  if (!v.active) return;
  watchUser(v);
  for (bool cross : {false, true}) {  // another island only when nothing is left on this one
    if (cross && !c_.crossable) break;
    works_.clear();
    cross_ = cross;
    for (std::size_t i = 0; i < v.active->size(); ++i) {
      if ((*v.active)[i].child >= 0) continue;
      auto w = activeWork(c_, v, i, cross, clock_.epochMs() / 1000, handIn_);
      overlay(w, hunted);
      works_.push_back(std::move(w));
    }
    if (std::any_of(works_.begin(), works_.end(), [](const auto& w) { return w.workable(); })) return;
  }
}

const ActiveWork* ActiveTasks::next() {
  const ActiveWork* best = nullptr;
  for (const auto& w : works_) {
    if (!w.workable() || (handIn_.root != 0 && w.root != handIn_.root)) continue;
    if (w.task == current_) {
      best = &w;
      break;
    }
    if (!best || w.distanceM < best->distanceM) best = &w;
  }
  current_ = best ? best->task : 0;
  if (best) {
    nothingMs_ = -1;
    announced_ = false;
  }
  return best;
}

bool ActiveTasks::settled() {
  auto now = clock_.monoMs();
  bool searching = std::any_of(works_.begin(), works_.end(), [](const auto& w) { return w.reason == kSearching; });
  if (nothingMs_ < 0 || searching || count(State::Closing) > 0) nothingMs_ = now;
  return now - nothingMs_ >= kSettleMs;
}

std::string ActiveTasks::rest() {
  if (count(State::Waiting) > 0) return "waiting for a timed step";
  if (!announced_) {
    announced_ = true;
    bus_.emit(ev::QuestAllDone{count(State::Ready), count(State::Blocked)});
  }
  return "every active task is ready to hand in or blocked";
}

std::optional<std::uint32_t> ActiveTasks::returnChoice(const QuestView& v, std::uint32_t task) const {
  if (!v.active) return std::nullopt;
  const auto& all = *v.active;
  const auto* q = findActive(all, task);
  if (!q) return std::nullopt;
  auto index = static_cast<std::size_t>(q - all.data());
  auto closes = closesOnReturn(all, index);
  bool asked = handIn_.root != 0 && all[rootOf(all, index)].id == handIn_.root;
  if (closes != Closes::Step && !asked && !(handIn_.automatic && closes == Closes::Root)) return std::nullopt;
  std::string why;
  return rewardChoice(all, index, handIn_, why);
}

int ActiveTasks::count(State s) const {
  return static_cast<int>(std::count_if(works_.begin(), works_.end(), [&](const auto& w) { return w.state == s; }));
}

nlohmann::json ActiveTasks::describe() const {
  nlohmann::json j{
      {"working", nlohmann::json::array()}, {"ready", nlohmann::json::array()}, {"blocked", nlohmann::json::array()}};
  for (const auto& w : works_) {
    nlohmann::json e{{"task", w.root}, {"step", w.task}, {"name", w.name}, {"state", activeStateName(w.state)}};
    if (!w.reason.empty()) e["reason"] = w.reason;
    if (auto ms = refusals_.leftMs(w.task); w.state == State::Blocked && ms > 0) e["retry_in_s"] = ms / 1000;
    for (std::size_t i = 0; i < w.choices.size(); ++i) {
      nlohmann::json items = nlohmann::json::array();
      for (const auto& it : w.choices[i].items) items.push_back({{"tid", it.tid}, {"count", it.count}});
      e["choices"].push_back({{"choice", i}, {"items", items}, {"random", w.choices[i].random}});
    }
    if (const auto& route = w.teleport) e["teleport"] = {{"hops", route->hops.size()}, {"fee", route->fee}};
    if (w.distanceM >= 0) e["distance_m"] = std::round(w.distanceM);
    j[w.state == State::Ready ? "ready" : w.state == State::Blocked ? "blocked" : "working"].push_back(std::move(e));
  }
  return j;
}

}  // namespace tcg::features
