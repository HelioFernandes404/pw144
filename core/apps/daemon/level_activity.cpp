#include "apps/daemon/level_activity.h"

#include "features/tk.h"
#include "game/quests.h"

#include <fstream>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

// Perfect World class ids (the Client's profession enum; PT-BR names on The Classic).
std::string className(int cls) {
  static const char* names[] = {"blademaster (Guerreiro)", "wizard (Mago)",       "psychic (Místico)",
                                "venomancer (Feiticeira)", "barbarian (Bárbaro)", "assassin (Mercenário)",
                                "archer (Arqueiro)",       "cleric (Sacerdote)"};
  return cls >= 0 && cls < 8 ? names[cls] : "unknown";
}

features::QuestConfig questConfig(const Services& s, LevelKit& kit) {
  auto c = kit.questData();
  c.catalog = game::loadTaskFile(s.acc.original / "data" / "tasks.data");
  c.excludedRoots = features::tkRoots();  // TK is its own activity: Auto Quest leaves its Tasks alone
  c.nav = &kit.nav();
  return c;
}

}  // namespace

LevelActivity::LevelActivity(const Services& s)
    : s_(s),
      kit_(s, {}),
      quest_(questConfig(s, kit_), s.exec, s.bus, s.clock),
      farmWanted_(s.autoStart),
      skipsPath_(s.acc.runDir / "quest-skips.json") {
  if (std::ifstream in(skipsPath_); in) quest_.restoreSkips(json::parse(in, nullptr, false));
}

void LevelActivity::loadFacts(const World& w, const TickState& t) {
  // Templates are static: read once the Client has loaded them (most tasks found).
  if (!t.ready || quest_.factsLoaded() || !w.inWorld() || s_.clock.monoMs() - factsTriedMs_ <= 30'000) return;
  factsTriedMs_ = s_.clock.monoMs();
  int found = game::fillTaskFacts(*w.memory, quest_.catalog());
  if (found * 2 > static_cast<int>(quest_.catalog().size())) {
    quest_.setFactsLoaded();
    s_.bus.emit(ev::QuestFactsLoaded{static_cast<int>(quest_.catalog().size()), found});
  }
}

void LevelActivity::tick(const World& w, const TickState& t) {
  if (questWanted_ && t.ready && quest_.phase() == features::QuestEngine::Phase::Stopped) quest_.start();
  quest_.setPaused(!t.ready || t.challengeActive);
  loadFacts(w, t);
  kit_.prepare(w);
  if (questWanted_ && quest_.phase() != features::QuestEngine::Phase::Stopped) tickQuest(w);
  // No task to work on: level normally until one becomes available (level ups unlock tasks).
  bool questIdle = questWanted_ && quest_.phase() == features::QuestEngine::Phase::Idle;
  if (questWanted_ && !questIdle && !questHunt_ && kit_.farm().phase() != features::FarmEngine::Phase::Stopped)
    kit_.farm().stop("quest_service");
  kit_.runFarm(w, t, farmWanted_ || questHunt_ || questIdle);
  kit_.serveNav(w, true);
}

void LevelActivity::tickQuest(const World& w) {
  const auto* host = w.host();
  if (!host) return;
  const auto& h = *host;
  auto reader = w.reader();
  features::QuestView qv{w.view.host,
                         w.character,
                         game::readActiveQuests(*w.memory, h.host),
                         game::readFinishedQuests(*w.memory, h.host),
                         reader.serviceNpcs(h),
                         reader.items(h),
                         reader.motion(h)};
  if (auto ti = reader.taskItems(h); ti && qv.items) qv.items->insert(qv.items->end(), ti->begin(), ti->end());
  quest_.tick(qv);
  askPlanner(w, qv);
  if (quest_.refusals() != refusals_) {
    refusals_ = quest_.refusals();
    std::ofstream(skipsPath_) << quest_.skips().dump();
  }
  kit_.follow(questHunt_, quest_.hunt(), "quest");
}

void LevelActivity::askPlanner(const World& w, const features::QuestView& qv) {
  const auto& character = w.character;
  const auto* host = w.host();
  if (!host || !s_.ai.available("quest-planner") || !quest_.factsLoaded() || !character || !qv.active || !qv.finished) return;
  auto cands = quest_.candidates(qv);
  std::string sig = std::to_string(character->level) + ":";
  for (const auto* t : cands) sig += std::to_string(t->id) + ",";
  for (const auto& q : *qv.active) sig += "a" + std::to_string(q.id);
  if (sig == lastPlanSig_ || cands.empty()) return;
  lastPlanSig_ = sig;
  const auto& here = host->position;
  const auto& ranks = kit_.questData().monsterRank;
  auto rankName = [&](std::uint32_t tid) -> std::string {
    auto it = ranks.find(tid);
    if (it == ranks.end()) return "unknown";
    return it->second == game::MonsterRank::Boss ? "boss" : it->second == game::MonsterRank::Elite ? "elite" : "normal";
  };
  const auto& info = kit_.monsters();
  json list = json::array();
  for (const auto* t : cands) {
    json mons = json::array();
    for (auto tid : t->monsterTids) {
      auto it = info.find(tid);
      mons.push_back({{"tid", tid},
                      {"name", it != info.end() ? it->second.name : ""},
                      {"level", it != info.end() ? it->second.level : 0},
                      {"hp", it != info.end() ? it->second.hp : 0},
                      {"exp", it != info.end() ? it->second.exp : 0},
                      {"rank", rankName(tid)},
                      {"spawn_distance_m", quest_.spawnDistance(tid, here)}});
    }
    list.push_back({{"id", t->id},
                    {"name", t->name},
                    {"method", t->method == 1   ? "kill"
                               : t->method == 3 ? "talk"
                               : t->method == 0 ? "steps"
                               : t->method == 2 ? "hand_over"
                                                : std::to_string(t->method)},
                    {"level", {t->levelMin, t->levelMax}},
                    {"exp", t->exp},
                    {"gold", t->gold},
                    {"giver_distance_m", quest_.spawnDistance(t->giverNpc, here)},
                    {"deliver_distance_m", quest_.spawnDistance(t->deliverNpc, here)},
                    {"monsters", mons}});
  }
  json active = json::array();
  for (const auto& q : *qv.active) active.push_back({{"id", q.id}, {"name", q.name}});
  s_.ai.send("quest-planner", json{{"type", "quest.plan_request"},
                                   {"id", ++planId_},
                                   {"character", {{"level", character->level}, {"class", className(kit_.classId())}}},
                                   {"candidates", list},
                                   {"active", active},
                                   {"refusals", quest_.refusalHistory()}});
  quest_.planRequested();
  s_.bus.emit(ev::QuestPlanRequested{planId_, static_cast<int>(cands.size()), character->level});
}

std::optional<json> LevelActivity::handle(const Command& c, const World& w) {
  json ok = {{"type", "ok"}, {"error", ""}};
  if (c.type == "quest.start" || c.type == "quest.stop") {  // Auto Quest drives Auto Farm
    questWanted_ = c.type == "quest.start" && !s_.observe;
    if (questWanted_) {
      farmWanted_ = false;
      kit_.farm().stop("quest_started");
    } else {
      quest_.stop();
      kit_.dropHunt(questHunt_, "quest_stopped");
    }
    return ok;
  }
  if (c.type == "farm.start" || c.type == "farm.stop") {
    farmWanted_ = c.type == "farm.start" && !s_.observe;
    if (farmWanted_ && c.req.value("here", false) && w.view.host) {
      kit_.farm().stop("ground_moved");
      kit_.farm().setGround(w.view.host->position.x, w.view.host->position.z);
    }
    if (!farmWanted_) kit_.farm().stop();
    return ok;
  }
  if (c.type == "nav.advice" && s_.ai.isFrom("navigator-advisor", c.client)) {
    kit_.applyAdvice(c.req, w);
    return json();
  }
  if (c.type == "quest.plan" && s_.ai.isFrom("quest-planner", c.client)) {
    if (c.req.value("id", 0) == planId_) {
      std::vector<std::uint32_t> order;
      for (const auto& id : c.req.value("order", json::array()))
        if (id.is_number_unsigned()) order.push_back(id.get<std::uint32_t>());
      quest_.setPlan(order);
      s_.bus.emit(ev::QuestPlanReceived{planId_, static_cast<int>(order.size()), order.empty() ? 0U : order.front(),
                                        c.req.value("why", std::string{}).substr(0, 300)});
    }
    return json();
  }
  return std::nullopt;
}

void LevelActivity::describe(json& j) const {
  kit_.describe(j);
  j["quest"] = quest_.status();
}

void LevelActivity::describeQuests(const features::QuestView& qv, json& out) const {
  out["rejected"] = quest_.rejections(qv);
  out["candidates"] = json::array();
  for (const auto* t : quest_.candidates(qv))
    out["candidates"].push_back({{"id", t->id},
                                 {"name", t->name},
                                 {"method", t->method},
                                 {"level", {t->levelMin, t->levelMax}},
                                 {"exp", t->exp},
                                 {"gold", t->gold},
                                 {"giver_npc", t->giverNpc},
                                 {"monsters", t->monsterTids}});
  out["facts_loaded"] = quest_.factsLoaded();
}

void LevelActivity::onAiGone(const std::string& role) {
  if (role == "quest-planner") quest_.clearPlan(), lastPlanSig_.clear();  // back to the nearest task
}

}  // namespace tcg::daemon
