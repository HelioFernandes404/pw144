#include "features/quest/rules.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
double dist(const platform::Vec3& a, const QuestPoint& p) { return distanceTo(a, p); }

// Untranslated (CJK) or "N/A" names: event, exchange and disabled tasks of the Chinese data.
bool placeholderName(const std::string& n) {
  if (n.find("N/A") != std::string::npos) return true;
  if (n.find("Troca") != std::string::npos) return true;  // item exchanges (Troca/Trocar), mostly at the mailbox
  return std::any_of(n.begin(), n.end(), [](char c) {
    auto b = static_cast<unsigned char>(c);
    return b >= 0xE4 && b <= 0xE9;  // UTF-8 lead bytes of U+4E00..U+9FFF
  });
}

// Items only from the accept itself: where any other comes from is not known (re/notes/quests.md).
bool given(const game::TaskInfo& t, const std::vector<game::QuestItem>& items) {
  return !items.empty() && std::all_of(items.begin(), items.end(), [&](const auto& w) {
    return std::any_of(t.given.begin(), t.given.end(), [&](const auto& g) { return g.tid == w.tid && g.count >= w.count; });
  });
}

// Why the steps of a several-steps task cannot be worked on ("" = they can).
std::string stepFilter(const QuestConfig& c, const game::TaskInfo& t) {
  if (t.steps.empty()) return "method";
  bool leaf = false;
  for (const auto& s : t.steps) {
    if (s.timeLimitS > 0) return "timed";
    if (s.method == 0) continue;  // nested container already flattened into its leaves
    leaf = true;
    bool ok = (s.method == 1 && !s.monsterTids.empty()) || (s.method == 2 && s.deliverNpc && given(t, s.items)) ||
              (s.method == 3 && s.deliverNpc) || (s.method == 4 && s.site && s.siteMap == 1) || (s.method == 5 && s.deliverNpc);
    if (!ok) return "step_method";
    if (s.deliverNpc && !c.npcSpawns.contains(s.deliverNpc)) return "step_npc";
    for (auto tid : s.monsterTids)
      if (!c.mobSpawns.contains(tid)) return "step_monster";
  }
  return leaf ? "" : "step_method";
}
}  // namespace

bool premisesMet(const game::TaskInfo& t, const std::set<std::uint32_t>& finished) {
  auto done = std::count_if(t.premises.begin(), t.premises.end(), [&](auto id) { return finished.contains(id); });
  return done >= (t.premisesNeeded > 0 ? t.premisesNeeded : static_cast<std::ptrdiff_t>(t.premises.size()));
}

const game::ActiveQuest* findActive(const std::vector<game::ActiveQuest>& list, std::uint32_t id) {
  auto it = std::find_if(list.begin(), list.end(), [&](const game::ActiveQuest& q) { return q.id == id; });
  return it == list.end() ? nullptr : &*it;
}

bool objectiveDone(const game::QuestMonster& m, const std::vector<game::InventoryItem>* items) {
  if (!m.dropItem) return m.wanted > 0 && m.killed >= m.wanted;
  return items && itemCount(m.dropItem, *items) >= std::max(m.dropWanted, 1);
}

int missingNeeded(const game::TaskInfo& t, const std::vector<game::InventoryItem>* items, std::uint32_t& tid) {
  for (const auto& need : t.needed) {
    int have = items ? itemCount(need.tid, *items) : 0;
    int want = std::max(need.count, 1);
    if (have < want) {
      tid = need.tid;
      return want - have;
    }
  }
  return 0;
}

bool questComplete(const game::ActiveQuest& q, const std::vector<game::InventoryItem>* items, std::int64_t nowUnix) {
  if (q.method == 3) return true;  // talk: done by talking to the deliver NPC
  if (q.method == 5)               // wait: 0x6061e0, accept_time + wait_seconds < now (wait 0 = no wait)
    return q.waitSeconds <= 0 || (q.acceptTime > 0 && nowUnix >= q.acceptTime + q.waitSeconds);
  if (q.method == 2)
    return items && !q.items.empty() && std::all_of(q.items.begin(), q.items.end(), [&](const auto& w) {
             return itemCount(w.tid, *items) >= std::max(w.count, 1);
           });
  if (q.method != 1 || q.monsters.empty()) return false;
  return std::all_of(q.monsters.begin(), q.monsters.end(), [&](const auto& m) { return objectiveDone(m, items); });
}

int huntProgress(const game::ActiveQuest& q, const Items* items) {
  int n = 0;
  for (const auto& m : q.monsters) n += m.killed + (m.dropItem && items ? itemCount(m.dropItem, *items) : 0);
  return n;
}

std::vector<game::ActiveQuest> withoutRoots(const std::vector<game::ActiveQuest>& all, const std::set<std::uint32_t>& roots) {
  std::vector<game::ActiveQuest> out;
  for (const auto& q : all) {
    bool off = roots.contains(q.id);
    for (int p = q.parent, guard = 0; p >= 0 && static_cast<std::size_t>(p) < all.size() && guard < 7; ++guard) {
      const auto& up = all[static_cast<std::size_t>(p)];
      off = off || roots.contains(up.id);
      p = up.parent;
    }
    if (!off) out.push_back(q);
  }
  return out;
}

std::string monsterFilter(const QuestConfig& c, std::uint32_t tid, int level) {
  auto r = c.monsterRank.find(tid);
  auto lv = c.monsterLevel.find(tid);
  if (lv != c.monsterLevel.end() && lv->second > level + c.monsterMaxAbove) return "monster_level";
  if (r == c.monsterRank.end()) return "";
  if (r->second == game::MonsterRank::Boss) return "boss";
  bool strong = lv != c.monsterLevel.end() && lv->second > level + c.eliteMaxAbove;
  return r->second == game::MonsterRank::Elite && strong ? "elite" : "";
}

std::string kindFilter(const QuestConfig& c, const game::TaskInfo& t, int level, bool factsLoaded) {
  if (!c.methods.contains(t.method)) return "method";
  if (t.method == 1 && t.monsterCount <= 0) return "no_monsters";
  if (t.timeLimitS > 0) return "timed";
  if (t.teamMembers > 0) return "party";
  for (auto tid : t.monsterTids)
    if (auto why = monsterFilter(c, tid, level); !why.empty()) return why;
  if (t.method == 2 && !given(t, t.items)) return "item_source";
  if (t.method == 0)
    if (auto why = stepFilter(c, t); !why.empty()) return why;
  if (factsLoaded && t.exp <= 0) return "no_exp";
  return "";
}

std::optional<QuestPoint> nearestSpawn(const QuestConfig& c, const SpawnMap& spawns, std::uint32_t tid,
                                       const platform::Vec3& from, bool cross, const std::vector<QuestPoint>& tried, bool wings) {
  auto it = spawns.find(tid);
  if (it == spawns.end()) return std::nullopt;
  std::optional<QuestPoint> best;
  QuestPoint here{from.x, from.y, from.z};
  auto isTried = [&](const QuestPoint& p) {
    return std::any_of(tried.begin(), tried.end(),
                       [&](const QuestPoint& t) { return std::hypot(p.x - t.x, p.z - t.z) <= c.huntRadiusM; });
  };
  for (const auto& p : it->second) {
    if (best && dist(from, p) >= dist(from, *best)) continue;
    if (isTried(p)) continue;
    if (!wings && c.reachable && !c.reachable(here, p)) continue;
    best = p;
  }
  if (best || !cross || !c.crossable) return best;
  std::vector<QuestPoint> far;
  for (const auto& p : it->second)
    if (dist(from, p) <= c.giverMaxDistM && !isTried(p)) far.push_back(p);
  std::sort(far.begin(), far.end(), [&](const auto& a, const auto& b) { return dist(from, a) < dist(from, b); });
  for (std::size_t i = 0; i < far.size() && i < 3; ++i)  // route searches are slow: the nearest few
    if (c.crossable(here, far[i])) return far[i];
  return best;
}

std::vector<QuestPoint> spawnsAround(const QuestConfig& c, const std::set<std::uint32_t>& tids, const QuestPoint& centre,
                                     double rangeM) {
  std::vector<QuestPoint> out;
  for (auto tid : tids) {
    auto it = c.mobSpawns.find(tid);
    if (it == c.mobSpawns.end()) continue;
    for (const auto& p : it->second) {
      if (std::hypot(p.x - centre.x, p.z - centre.z) > rangeM || (c.reachable && !c.reachable(centre, p))) continue;
      auto at = c.standable ? c.standable(centre, p) : p;
      if (at && std::find(out.begin(), out.end(), *at) == out.end()) out.push_back(*at);
    }
  }
  return out;
}

bool classAllowed(const game::TaskInfo& t, int classId) {
  return classId < 0 || t.classes.empty() ||
         std::find(t.classes.begin(), t.classes.end(), static_cast<std::uint32_t>(classId)) != t.classes.end();
}

Eligibility eligibility(const QuestConfig& c, const game::TaskInfo& t, const QuestView& v, bool skipped, bool factsLoaded,
                        bool cross) {
  Eligibility e;
  if (!v.host || !v.character || !v.active || !v.finished) return e;
  int level = v.character->level;
  if (!t.giverNpc || placeholderName(t.name) || c.excludedRoots.contains(t.id)) return e;
  if (t.levelMin > level + c.maxQuestLevelAbove || (t.levelMax > 0 && level > t.levelMax)) return e;
  e.relevant = true;
  auto reject = [&](std::string why) {
    e.rejected = std::move(why);
    return e;
  };
  if (v.finished->contains(t.id)) return reject("finished");
  if (findActive(*v.active, t.id)) return reject("active");
  if (v.failed && v.failed->contains(t.id) && !t.retakeFailed) return reject("failed");
  if (skipped) return reject("skipped");
  if (!classAllowed(t, v.character->classId)) return reject("class");
  if (!premisesMet(t, *v.finished)) return reject("prerequisite");
  if (auto k = kindFilter(c, t, level, factsLoaded); !k.empty())
    return reject(k == "method" ? "method:" + std::to_string(t.method) : k);
  std::uint32_t missing = 0;
  if (missingNeeded(t, v.items ? &*v.items : nullptr, missing) > 0 && !c.shopOffers.contains(missing))
    return reject("missing_item");
  auto p = nearestSpawn(c, c.npcSpawns, t.giverNpc, v.host->position, cross);
  if (!p) return reject(c.npcSpawns.contains(t.giverNpc) ? "giver_other_island" : "giver_unknown");
  e.giverM = dist(v.host->position, *p);
  if (e.giverM > c.giverMaxDistM) return reject("giver_far");
  return e;
}

}  // namespace tcg::features
