#include "apps/daemon/character_queries.h"

#include "features/quest/active_tasks.h"
#include "features/quest/explain.h"
#include "features/quest/rules.h"
#include "features/wear.h"
#include "game/skills.h"

#include <algorithm>
#include <cmath>

namespace tcg::daemon {

using nlohmann::json;

const std::map<std::string, CharacterQueries::Answer>& CharacterQueries::table() {
  static const std::map<std::string, Answer> t{
      {"char.state", &CharacterQueries::character},   {"quest.rewards", &CharacterQueries::rewards},
      {"quest.why", &CharacterQueries::why},          {"quest.suggest", &CharacterQueries::suggest},
      {"npc.list", &CharacterQueries::npcs},          {"npc.shop", &CharacterQueries::shop},
      {"mobs.list", &CharacterQueries::mobs},         {"skill.list", &CharacterQueries::skills},
      {"teleport.list", &CharacterQueries::teleports}};
  return t;
}

json CharacterQueries::answer(const Command& c, const World& w, const View& v) {
  auto it = table().find(c.type);
  return it == table().end() ? socketError("unknown request") : (this->*it->second)(c.req, w, v);
}

json CharacterQueries::character(const json&, const World& w, const View& v) {
  if (!v.character || !v.host) return socketError("the character is not readable now");
  const auto& c = *v.character;
  json out{{"type", "char.state"},
           {"level", c.level},
           {"exp", c.exp},
           {"class", game::className(c.classId)},
           {"attributes", {{"str", c.str}, {"agi", c.agi}, {"int", c.intel}, {"vit", c.vit}}},
           {"free_points", c.unspentPoints},
           {"map", mapPoint(v.host->position.x, v.host->position.z)}};
  if (int need = facts_.expToLeave(c.level); need > 0) out["exp_to_level"] = std::max(0, need - c.exp);
  if (w.vitals)
    out.update({{"hp", w.vitals->hp}, {"max_hp", w.vitals->maxHp}, {"mp", w.vitals->mp}, {"max_mp", w.vitals->maxMp}});
  if (v.money) out["gold"] = *v.money;
  if (w.inventory) out["bag_free"] = w.inventory->free;
  auto list = [&](const std::optional<std::vector<game::InventoryItem>>& items) {
    json l = json::array();
    if (items)
      for (const auto& i : *items) {
        auto e = facts_.itemJson(i.tid, i.count);
        e["slot"] = i.slot;
        if (i.equipMask) e["wearable"] = true;
        l.push_back(std::move(e));
      }
    return l;
  };
  auto reader = w.reader();
  if (v.worn) out["equipment"] = list(v.worn);
  if (auto bag = reader.items(*v.host)) out["bag"] = list(bag);
  if (auto quest = reader.taskItems(*v.host)) out["quest_items"] = list(quest);
  return out;
}

json CharacterQueries::rewardItem(const game::QuestItem& i, const View& v) const {
  auto e = facts_.itemJson(i.tid, i.count);
  const auto* info = facts_.item(i.tid);
  if (!info || !info->equipMask) return e;
  json need = json::object();
  for (const auto& [name, value] : {std::pair{"level", info->level}, std::pair{"str", info->str}, std::pair{"agi", info->agi},
                                    std::pair{"int", info->intel}, std::pair{"vit", info->vit}})
    if (value > 0) need[name] = value;
  e["requires"] = need;
  if (v.character) {
    auto missing = features::wearBlocks(*info, *v.character);
    e["can_wear"] = missing.empty();
    if (!missing.empty()) e["missing"] = missing;
  }
  if (!v.worn) return e;
  auto slot = features::wearSlot(info->equipMask, *v.worn);
  if (!slot) return e;
  e["slot"] = *slot;
  for (const auto& now : *v.worn)
    if (now.slot == *slot) e["replaces"] = facts_.itemJson(now.tid, now.count);
  return e;
}

json CharacterQueries::rewards(const json& req, const World& w, const View& v) {
  auto root = quest_.rootOf(req.value("task", 0U));
  auto awards = game::taskAwards(*w.memory, root);
  if (!awards) return socketError("the Client has no such Task");
  json steps = json::array();
  for (const auto& a : *awards) {
    json e{{"step", a.task}, {"exp", a.exp}, {"gold", a.gold}};
    for (std::size_t i = 0; i < a.choices.size(); ++i) {
      json items = json::array();
      for (const auto& it : a.choices[i].items) items.push_back(rewardItem(it, v));
      e["rewards"].push_back({{"choice", i}, {"items", items}, {"random", a.choices[i].random}});
    }
    e["choose"] = a.choices.size() > 1;
    for (auto id : {a.task, root})
      if (auto it = quest_.chosen().find(id); it != quest_.chosen().end()) e["chosen"] = it->second;
    steps.push_back(std::move(e));
  }
  return {{"type", "quest.rewards"}, {"task", root}, {"awards", steps}};
}

json CharacterQueries::teleports(const json&, const World& w, const View& v) {
  auto limits = kit_.teleportLimits(w);
  if (!limits || !v.host) return socketError("the waypoints are not readable now");
  const auto& p = v.host->position;
  json list = json::array();
  for (auto id : limits->activated) {
    const auto* wp = kit_.teleports().waypoint(id);
    if (!wp) continue;  // another world
    features::QuestPoint to{wp->x, wp->y, wp->z};
    json e{{"index", id},
           {"name", wp->name},
           {"map", mapPoint(wp->x, wp->z)},
           {"distance_m", std::round(features::distanceTo(p, to))}};
    auto route = kit_.teleportRoute({p.x, p.y, p.z}, to, *limits);
    e["teleports"] = route.has_value();  // false: no route pays off, or none can be paid
    if (route) e.update({{"fee", route->fee}, {"hops", route->hops.size()}});
    list.push_back(std::move(e));
  }
  std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return a["distance_m"] < b["distance_m"]; });
  return {{"type", "teleport.list"}, {"gold", limits->money}, {"waypoints", list}};
}

const game::TaskInfo* CharacterQueries::taskInfo(std::uint32_t id) const {
  const features::QuestEngine& q = quest_;
  for (const auto& t : q.config().catalog)
    if (t.id == id) return &t;
  return nullptr;
}

// Without the search for swims between islands: it can take most of a minute, and a query must not
// hold the Daemon.
features::QuestConfig CharacterQueries::quickConfig() const {
  const features::QuestEngine& q = quest_;
  auto c = q.config();
  c.crossable = {};
  return c;
}

std::string CharacterQueries::mobName(std::uint32_t tid) const {
  auto it = kit_.monsters().find(tid);
  return it == kit_.monsters().end() ? "" : it->second.name;
}

json CharacterQueries::why(const json& req, const World&, const View& v) {
  auto root = quest_.rootOf(req.value("task", 0U));
  const auto* t = taskInfo(root);
  if (!t) return socketError("no such Task");
  json out{{"type", "quest.why"}, {"task", root}, {"name", t->name}, {"exp", t->exp}, {"facts_loaded", quest_.factsLoaded()}};
  if (v.active && features::findActive(*v.active, root)) {
    out["state"] = "active";
    quest_.look(v);
    out["steps"] = json::array();
    for (const auto& w : quest_.works())
      if (w.root == root) out["steps"].push_back({{"step", w.task}, {"state", activeStateName(w.state)}, {"reason", w.reason}});
    return out;
  }
  auto config = quickConfig();
  out["reasons"] = json::array();
  bool accept = true;
  for (const auto& r : features::whyNot(config, *t, v, quest_.factsLoaded())) {
    json e{{"reason", r.what}, {"blocks_accept", r.blocksAccept}};
    if (r.needed) e.update({{"needed", r.needed}, {"has", r.has}});
    for (auto id : r.ids) {
      const auto* p = r.what == "prerequisite" ? taskInfo(id) : nullptr;
      e["missing"].push_back(r.what == "prerequisite" ? json{{"task", id}, {"name", p ? p->name : ""}}
                                                      : facts_.itemJson(id, r.needed - r.has));
    }
    accept = accept && !r.blocksAccept;
    out["reasons"].push_back(std::move(e));
  }
  if (auto left = quest_.refusedLeftMs(root); left > 0) out["refused_recently_s"] = left / 1000;
  out["state"] = !accept ? "blocked" : out["reasons"].empty() ? "available" : "not_for_us";
  if (t->giverNpc) {
    out["giver"] = {{"npc", t->giverNpc}, {"name", facts_.npcName(t->giverNpc)}};
    auto way = features::wayTo(config, config.npcSpawns, t->giverNpc, v);
    if (way.at.x != 0) out["giver"]["map"] = mapPoint(way.at.x, way.at.z);
    if (!way.reason.empty()) out["giver"]["way"] = way.reason;
    if (way.teleport) out["giver"]["teleport"] = facts_.routeJson(*way.teleport);
  }
  return out;
}

json CharacterQueries::stopJson(const features::PlanStop& s) const {
  using Kind = features::PlanStop::Kind;
  json e{{"map", mapPoint(s.at.x, s.at.z)}};
  switch (s.kind) {
    case Kind::Accept: e["do"] = "accept"; break;
    case Kind::Talk: e["do"] = "talk"; break;
    case Kind::Wait: return {{"do", "wait"}, {"seconds", s.seconds}};
    case Kind::Hunt:
      e.update({{"do", "kill"}, {"monster", s.tid}, {"name", mobName(s.tid)}, {"level", s.level}, {"kills", s.count}});
      return e;
  }
  e.update({{"npc", s.tid}, {"name", facts_.npcName(s.tid)}});
  return e;
}

json CharacterQueries::suggest(const json& req, const World& w, const View& v) {
  if (!v.host || !v.character || !v.active || !v.finished) return socketError("the Tasks are not readable now");
  if (!quest_.factsLoaded()) return socketError("the Client has not loaded the Tasks yet");
  auto number = [&](const char* k, double def) { return req.contains(k) && req[k].is_number() ? req[k].get<double>() : def; };
  features::PlanSpeeds speeds;
  speeds.wings = v.canFly;
  speeds.walkMps = std::max(0.5, number("speed", speeds.walkMps));
  speeds.killS = std::max(1.0, number("kill_s", speeds.killS));
  features::PlanLimits limits;
  limits.seconds = std::clamp(number("minutes", 60), 1.0, 240.0) * 60;
  limits.monsterMaxAbove = quest_.config().monsterMaxAbove;
  auto config = quickConfig();
  features::PlanSource source{config, v, true, 3, number("range", 1500), {}, {}};
  source.monsterExp = [this](std::uint32_t tid) {
    auto it = kit_.monsters().find(tid);
    return it == kit_.monsters().end() ? 0 : it->second.exp;
  };
  source.skipped = [this](std::uint32_t id) { return quest_.refusedLeftMs(id) > 0; };
  auto tasks = features::planTasks(source, speeds);
  const auto& p = v.host->position;
  features::PlanStart start{
      {p.x, p.y, p.z}, v.character->level, v.character->exp, *v.finished, [this](int l) { return facts_.expToLeave(l); }};
  auto plan = features::planQuests(tasks, start, speeds, limits);
  json order = json::array();
  for (const auto& o : plan.order) {
    const auto& t = tasks[o.task];
    json e{{"task", t.id},
           {"name", t.name},
           {"active", t.active},
           {"exp", t.exp},
           {"minutes", std::round((o.endS - o.startS) / 6) / 10}};
    e.update({{"level_after", o.levelAfter}, {"exp_after", o.expAfter}, {"stops", json::array()}});
    for (const auto& s : t.stops) e["stops"].push_back(stopJson(s));
    if (auto awards = game::taskAwards(*w.memory, t.id))
      for (const auto& a : *awards)
        if (a.choices.size() > 1) e["needs_choice"] = true;
    order.push_back(std::move(e));
  }
  json assume{{"one_task_at_a_time", true},
              {"flies", speeds.wings},
              {"walk_m_per_s", speeds.walkMps},
              {"seconds_per_kill", speeds.killS}};
  assume.update({{"seconds_per_talk", speeds.talkS},
                 {"giver_within_m", source.rangeM},
                 {"levels_ahead", source.levelsAhead},
                 {"deaths", 0},
                 {"swims", false}});
  if (speeds.wings) assume.update({{"fly_m_per_s", speeds.flyMps}, {"flight_overhead_s", speeds.flyOverheadS}});
  return {{"type", "quest.suggest"},
          {"minutes", std::round(plan.seconds / 6) / 10},
          {"exp", plan.exp},
          {"exp_per_minute", plan.seconds > 0 ? std::round(static_cast<double>(plan.exp) * 60 / plan.seconds) : 0},
          {"level", v.character->level},
          {"level_after", plan.level},
          {"exp_after", plan.expAt},
          {"considered", tasks.size()},
          {"order", order},
          {"assumptions", assume}};
}

json CharacterQueries::npcs(const json&, const World&, const View& v) {
  if (!v.host || !v.npcs) return socketError("the NPCs are not readable now");
  json list = json::array();
  for (const auto& n : *v.npcs)
    list.push_back({{"npc", n.tid},
                    {"name", facts_.npcName(n.tid)},
                    {"map", mapPoint(n.position.x, n.position.z)},
                    {"distance_m", std::round(game::distance2d(n.position, v.host->position))},
                    {"shop", !facts_.shop(n.tid).empty()}});
  std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return a["distance_m"] < b["distance_m"]; });
  return {{"type", "npc.list"}, {"npcs", list}};
}

json CharacterQueries::shop(const json& req, const World&, const View& v) {
  if (!v.host) return socketError("not in world");
  json err, list = json::array();
  auto wanted = req.contains("npc") ? req["npc"] : json();
  auto tid = wanted.is_number_unsigned()
                 ? wanted.get<std::uint32_t>()
                 : facts_.byName(facts_.npcNames(), quest_.config().npcSpawns,
                                 wanted.is_string() ? wanted.get<std::string>() : "", v.host->position, err);
  if (!tid) return err;
  for (const auto& g : facts_.shop(tid)) {
    auto e = facts_.itemJson(g.tid, 1);
    e.erase("count");
    if (const auto* i = facts_.item(g.tid)) {
      if (i->price > 0) e["price"] = i->price;
      if (i->equipMask && v.character) e["can_wear"] = features::wearBlocks(*i, *v.character).empty();
    }
    list.push_back(std::move(e));
  }
  if (list.empty()) return socketError("that NPC sells nothing");
  return {{"type", "npc.shop"}, {"npc", tid}, {"name", facts_.npcName(tid)}, {"gold", v.money.value_or(0)}, {"goods", list}};
}

json CharacterQueries::skills(const json& req, const World&, const View& v) {
  if (!v.character || !v.skills || !v.money || !v.items) return socketError("the skills are not readable now");
  const auto& c = *v.character;
  json out{{"type", "skill.list"},
           {"class", game::className(c.classId)},
           {"level", c.level},
           {"spirit", c.spirit},
           {"gold", *v.money}};
  out.update({{"cultivation", c.cultivation}, {"learned", json::array()}, {"now", json::array()}, {"later", json::array()}});
  const auto& all = facts_.lessons();
  for (const auto& s : *v.skills) {
    json e{{"skill", s.id}, {"level", s.level}};
    if (auto it = all.find(s.id); it != all.end()) e.update({{"name", it->second.name}, {"top_level", it->second.steps.size()}});
    out["learned"].push_back(std::move(e));
  }
  // Later: those the next levels bring, unless every one is asked for.
  bool every = req.value("all", false);
  for (const auto& l : features::lessons(all, features::studentOf(c, *v.money, *v.skills, *v.items))) {
    if (l.missing.empty())
      out["now"].push_back(facts_.lessonJson(l));
    else if (every || l.cost.level <= c.level + 10)
      out["later"].push_back(facts_.lessonJson(l));
  }
  return out;
}

json CharacterQueries::mobs(const json& req, const World& w, const View& v) {
  auto near = req.contains("near") && req["near"].is_number() ? req["near"].get<double>() : 100.0;
  auto all = v.host ? w.reader().monsters(*v.host) : std::nullopt;
  if (!all) return socketError("the monsters are not readable now");
  json list = json::array();
  for (const auto& m : *all) {
    double d = game::distance2d(m.position, v.host->position);
    if (d > near) continue;
    json e{{"monster", m.tid},
           {"name", mobName(m.tid)},
           {"level", m.level},
           {"distance_m", std::round(d)},
           {"map", mapPoint(m.position.x, m.position.z)}};
    if (m.maxHp > 0) e.update({{"hp", m.hp}, {"max_hp", m.maxHp}});  // the server tells it for the target only
    if (auto t = kit_.monsters().find(m.tid); t != kit_.monsters().end())
      e.update({{"full_hp", t->second.hp}, {"aggressive", t->second.aggressive}});
    list.push_back(std::move(e));
  }
  std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return a["distance_m"] < b["distance_m"]; });
  return {{"type", "mobs.list"}, {"near_m", near}, {"monsters", list}};
}

}  // namespace tcg::daemon
