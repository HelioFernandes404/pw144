#include "features/quest/planner.h"

#include "features/quest/active_tasks.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>

namespace tcg::features {

namespace {

constexpr double kBucketS = 60;

double gap(const QuestPoint& a, const QuestPoint& b) { return std::hypot(a.x - b.x, a.z - b.z); }

struct State {
  QuestPoint at;
  double seconds = 0;
  int level = 1, exp = 0;
  long long total = 0;
  std::vector<PlannedTask> order;
};

bool taken(const State& s, std::size_t task) {
  return std::any_of(s.order.begin(), s.order.end(), [&](const PlannedTask& p) { return p.task == task; });
}

bool open(const std::vector<PlanTask>& all, const PlanTask& t, const State& s, const std::set<std::uint32_t>& finished,
          int above) {
  if (t.monsterLevel > s.level + above) return false;
  if (t.active) return true;
  if (s.level < t.levelMin || (t.levelMax > 0 && s.level > t.levelMax)) return false;
  int met = 0;
  for (auto p : t.premises)
    met += finished.contains(p) ||
           std::any_of(s.order.begin(), s.order.end(), [&](const PlannedTask& d) { return all[d.task].id == p; });
  int needed = t.premisesNeeded > 0 ? t.premisesNeeded : static_cast<int>(t.premises.size());
  return met >= needed;
}

void gain(State& s, int exp, const PlanStart& start) {
  s.exp += exp;
  s.total += exp;
  for (int need = start.expToLeave ? start.expToLeave(s.level) : 0; need > 0 && s.exp >= need; need = start.expToLeave(s.level)) {
    s.exp -= need;
    ++s.level;
  }
}

State after(const State& s, const PlanTask& t, std::size_t index, const PlanStart& start, const PlanSpeeds& speeds) {
  State n = s;
  int kills = 0;
  for (const auto& stop : t.stops) {
    n.seconds += travelSeconds(speeds, n.at, stop.at) + stop.seconds;
    n.at = stop.at;
    kills += stop.exp;
  }
  gain(n, kills, start);
  gain(n, t.exp, start);
  n.order.push_back({index, s.seconds, n.seconds, n.level, n.exp});
  return n;
}

// The same Tasks done, in another order: only the quickest is worth keeping.
std::vector<std::size_t> doneSet(const State& s) {
  std::vector<std::size_t> out;
  for (const auto& p : s.order) out.push_back(p.task);
  std::sort(out.begin(), out.end());
  return out;
}

// ---------------------------------------------------------------- the Tasks to choose from

struct Builder {
  const PlanSource& s;
  const PlanSpeeds& speeds;
  PlanTask t;
  QuestPoint at;

  std::optional<QuestPoint> nearest(const SpawnMap& map, std::uint32_t tid) const {
    return nearestSpawn(s.config, map, tid, {at.x, at.y, at.z}, false, {}, speeds.wings);
  }
  bool stop(PlanStop::Kind kind, std::uint32_t tid, const SpawnMap& map, double seconds) {
    auto p = nearest(map, tid);
    if (!p) return false;
    t.stops.push_back({kind, tid, *p, 0, 0, 0, seconds});
    at = *p;
    return true;
  }
  bool hunt(const std::vector<game::QuestMonster>& monsters, const Items* items) {
    for (const auto& m : monsters) {
      if (objectiveDone(m, items)) continue;
      int kills = m.wanted - m.killed;
      if (m.dropItem) {
        int left = std::max(m.dropWanted, 1) - (items ? itemCount(m.dropItem, *items) : 0);
        kills = static_cast<int>(std::ceil(static_cast<float>(left) / (m.dropChance > 0 ? std::min(m.dropChance, 1.0F) : 1.0F)));
      }
      if (!stop(PlanStop::Kind::Hunt, m.tid, s.config.mobSpawns, kills * speeds.killS)) return false;
      auto& h = t.stops.back();
      h.count = kills;
      if (auto l = s.config.monsterLevel.find(m.tid); l != s.config.monsterLevel.end()) h.level = l->second;
      h.exp = s.monsterExp ? s.monsterExp(m.tid) * kills : 0;
      t.monsterLevel = std::max(t.monsterLevel, h.level);
    }
    return true;
  }
  bool talk(std::uint32_t npc) { return !npc || stop(PlanStop::Kind::Talk, npc, s.config.npcSpawns, speeds.talkS); }
  // One step: its objective, then its NPC.
  bool step(int method, const std::vector<game::QuestMonster>& kills, std::uint32_t npc, int waitSeconds, const Items* items) {
    if (method == 5) t.stops.push_back({PlanStop::Kind::Wait, 0, at, 0, 0, 0, static_cast<double>(waitSeconds)});
    if (method == 1 && !hunt(kills, items)) return false;
    return method == 0 || method == 1 || method == 2 || method == 3 || method == 5 ? talk(npc) : false;
  }
  bool steps(const game::TaskInfo& info, std::size_t from) {
    for (std::size_t i = from; i < info.steps.size(); ++i) {
      const auto& st = info.steps[i];
      if (!step(st.method, st.kills, st.deliverNpc, st.waitSeconds, nullptr)) return false;
    }
    return true;
  }
};

const game::TaskInfo* infoOf(const QuestConfig& c, std::uint32_t id) {
  for (const auto& t : c.catalog)
    if (t.id == id) return &t;
  return nullptr;
}

void describe(Builder& b, const game::TaskInfo& info) {
  b.t.id = info.id;
  b.t.name = info.name;
  b.t.levelMin = info.levelMin;
  b.t.levelMax = info.levelMax;
  b.t.exp = info.exp;
  b.t.premises = info.premises;
  b.t.premisesNeeded = info.premisesNeeded;
}

// A Task not accepted yet: giver, objectives, hand-in.
bool offer(Builder& b, const game::TaskInfo& info) {
  const auto from = b.at;  // the character
  describe(b, info);
  if (!b.stop(PlanStop::Kind::Accept, info.giverNpc, b.s.config.npcSpawns, b.speeds.talkS)) return false;
  if (gap(b.at, from) > b.s.rangeM) return false;
  if (info.steps.empty()) return b.step(info.method, info.kills, info.deliverNpc, info.waitSeconds, nullptr);
  return b.steps(info, 0) && (b.t.stops.size() > 1);
}

// An active one: what is left of its current step, then the steps after it.
bool resume(Builder& b, const game::TaskInfo& info, const std::vector<game::ActiveQuest>& all, std::size_t root) {
  describe(b, info);
  b.t.active = true;
  std::size_t leaf = root;
  for (int guard = 0; all[leaf].child >= 0 && static_cast<std::size_t>(all[leaf].child) < all.size() && guard < 8; ++guard)
    leaf = static_cast<std::size_t>(all[leaf].child);
  const auto& q = all[leaf];
  const auto* items = b.s.view.items ? &*b.s.view.items : nullptr;
  auto kills = q.monsters;
  std::size_t next = 0;
  for (std::size_t i = 0; i < info.steps.size(); ++i)
    if (info.steps[i].id == q.id) {
      next = i + 1;
      for (auto& m : kills)  // the active entry has the counters, the template the drop chances
        for (const auto& k : info.steps[i].kills)
          if (k.tid == m.tid) m.dropChance = k.dropChance;
    }
  for (auto& m : kills)
    for (const auto& k : info.kills)
      if (leaf == root && k.tid == m.tid) m.dropChance = k.dropChance;
  if (!b.step(q.method, kills, q.deliverNpc, q.waitSeconds, items)) return false;
  return (info.steps.empty() || next == 0 || b.steps(info, next)) && !b.t.stops.empty();
}

}  // namespace

double travelSeconds(const PlanSpeeds& s, const QuestPoint& a, const QuestPoint& b) {
  double d = gap(a, b), walk = d * s.detour / s.walkMps;
  return s.wings && d > s.flyMinM ? std::min(walk, s.flyOverheadS + d / s.flyMps) : walk;
}

QuestPlan planQuests(const std::vector<PlanTask>& tasks, const PlanStart& start, const PlanSpeeds& speeds,
                     const PlanLimits& limits) {
  std::map<int, std::vector<State>> open_;  // by minute
  State first;
  first.at = start.here;
  first.level = start.level;
  first.exp = start.exp;
  State best = first;
  open_[0].push_back(first);
  std::size_t expanded = 0;
  while (!open_.empty() && expanded < limits.maxStates) {
    auto states = std::move(open_.begin()->second);
    open_.erase(open_.begin());
    std::sort(states.begin(), states.end(),
              [](const State& a, const State& b) { return a.total != b.total ? a.total > b.total : a.seconds < b.seconds; });
    std::set<std::vector<std::size_t>> seen;
    std::size_t kept = 0;
    for (const auto& s : states) {
      if (kept >= limits.perMinute) break;
      if (!seen.insert(doneSet(s)).second) continue;
      ++kept;
      ++expanded;
      if (s.total > best.total || (s.total == best.total && s.seconds < best.seconds)) best = s;
      for (std::size_t i = 0; i < tasks.size(); ++i) {
        if (taken(s, i) || !open(tasks, tasks[i], s, start.finished, limits.monsterMaxAbove)) continue;
        auto n = after(s, tasks[i], i, start, speeds);
        if (n.seconds > limits.seconds) continue;
        // Never back into the minute being read: a Task always takes some time.
        auto minute = std::max(static_cast<int>(n.seconds / kBucketS), static_cast<int>(s.seconds / kBucketS) + 1);
        open_[minute].push_back(std::move(n));
      }
    }
  }
  return {best.order, best.seconds, best.total, best.level, best.exp};
}

std::vector<PlanTask> planTasks(const PlanSource& s, const PlanSpeeds& speeds) {
  std::vector<PlanTask> out;
  if (!s.view.host || !s.view.character || !s.view.active || !s.view.finished) return out;
  const auto& here = s.view.host->position;
  int level = s.view.character->level;
  auto fresh = [&] { return Builder{s, speeds, {}, {here.x, here.y, here.z}}; };
  const auto& all = *s.view.active;
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (all[i].parent >= 0 || s.config.excludedRoots.contains(all[i].id)) continue;
    auto b = fresh();
    if (const auto* info = infoOf(s.config, all[i].id); info && resume(b, *info, all, i)) out.push_back(std::move(b.t));
  }
  // Tasks behind others of this list count too: what is asked for is possible once they are done.
  std::set<std::uint32_t> reachable = *s.view.finished;
  for (const auto& t : out) reachable.insert(t.id);
  std::set<std::uint32_t> added;
  for (bool more = true; more;) {
    more = false;
    for (const auto& info : s.config.catalog) {
      if (added.contains(info.id) || reachable.contains(info.id) || !info.giverNpc) continue;
      if (!classAllowed(info, s.view.character->classId)) continue;
      if (info.name.empty() || s.config.excludedRoots.contains(info.id)) continue;
      if (info.levelMin > level + s.levelsAhead || (info.levelMax > 0 && level > info.levelMax)) continue;
      if (s.view.failed && s.view.failed->contains(info.id) && !info.retakeFailed) continue;
      if ((s.skipped && s.skipped(info.id)) || !premisesMet(info, reachable)) continue;
      std::uint32_t missing = 0;
      if (missingNeeded(info, s.view.items ? &*s.view.items : nullptr, missing) > 0) continue;
      if (!kindFilter(s.config, info, level + s.levelsAhead, s.factsLoaded).empty()) continue;
      added.insert(info.id);
      auto b = fresh();
      if (!offer(b, info)) continue;
      out.push_back(std::move(b.t));
      reachable.insert(info.id);
      more = true;
    }
  }
  return out;
}

}  // namespace tcg::features
