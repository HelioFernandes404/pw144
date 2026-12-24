#include "apps/daemon/level_activity.h"

#include "features/tk.h"
#include "game/quests.h"
#include "platform/desktop.h"

#include <algorithm>
#include <fstream>
#include <set>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

features::QuestConfig questConfig(const Services& s, LevelKit& kit, const TeleportFacts& teleports) {
  auto c = kit.questData();
  c.catalog = game::loadTaskFile(s.acc.original / "data" / "tasks.data");
  c.excludedRoots = features::tkRoots();  // TK is its own activity: Auto Quest leaves its Tasks alone
  c.activeOnly = s.acc.questActiveOnly;
  c.resumeDelayMs = s.acc.questResumeDelayMs;
  c.huntRangeM = s.acc.questHuntRangeM;
  c.handIn = s.acc.questHandIn;
  if (c.activeOnly) c.service.settleMs = 1500, c.service.tries = 4;  // what worked live (scripts/quest-run)
  c.nav = &kit.nav();
  c.teleportRoute = [&kit, &teleports](const features::QuestPoint& a, const features::QuestPoint& b) {
    return teleports.limits && !teleports.allowed ? kit.teleportRoute(a, b, *teleports.limits) : std::nullopt;
  };
  return c;
}

}  // namespace

LevelActivity::LevelActivity(const Services& s)
    : s_(s),
      kit_(s, {}),
      teleports_{std::nullopt, !s.acc.questActiveOnly},  // active_only: the user decides (needs_teleport)
      quest_(questConfig(s, kit_, teleports_), s.exec, s.bus, s.clock),
      facts_(s.acc),
      desk_(s, kit_, quest_, teleports_, facts_),
      queries_(kit_, quest_, facts_),
      farmWanted_(s.autoStart),
      skipsPath_(s.acc.runDir / "quest-skips.json") {
  kit_.nav().allowTeleports(teleports_.allowed);
  if (std::ifstream in(skipsPath_); in) quest_.restoreSkips(json::parse(in, nullptr, false));
  s.bus.addHook([](std::string_view name, const json& f) {
    if (name == ev::QuestAllDone::kName)
      platform::notify("tcg: missões prontas", std::to_string(f.value("ready", 0)) + " para entregar, " +
                                                   std::to_string(f.value("blocked", 0)) + " que não consigo fazer");
  });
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
  bool engine = (questWanted_ || desk_.errand()) && !desk_.guiding();
  if (engine && t.ready && quest_.phase() == features::QuestEngine::Phase::Stopped) quest_.start();
  quest_.setPaused(!t.ready || t.challengeActive);
  s_.phase("quest facts");
  loadFacts(w, t);
  kit_.prepare(w);
  const auto* host = w.host();
  auto qv = host && (engine || desk_.busy()) ? std::optional(questView(w, *host)) : std::nullopt;
  if (qv) kit_.farm().setWings(qv->canFly);
  s_.phase("quest");
  if (engine && qv && quest_.phase() != features::QuestEngine::Phase::Stopped) tickQuest(w, *qv);
  s_.phase("job");
  if (qv && t.ready && !t.challengeActive) desk_.tick(*qv);
  if (auto hunt = desk_.hunt()) {
    kit_.follow(jobHunt_, hunt, "job");
  } else if (jobHunt_) {
    kit_.dropHunt(jobHunt_, "job_over");
  }
  if (engine && !questWanted_ && !desk_.errand()) {  // the job is over, and nobody asked for the rest
    quest_.stop("job_over");
    kit_.dropHunt(questHunt_, "job_over");
  }
  // No task to work on: level normally until one becomes available (level ups unlock tasks).
  bool questIdle = questWanted_ && !desk_.guiding() && quest_.levelsWhenIdle();
  if ((questWanted_ || desk_.busy()) && !questIdle && !questHunt_ && !jobHunt_ &&
      kit_.farm().phase() != features::FarmEngine::Phase::Stopped)
    kit_.farm().stop("quest_service");
  s_.phase("farm");
  kit_.runFarm(w, t, farmWanted_ || questHunt_ || jobHunt_ || questIdle);
  s_.phase("navigator");
  kit_.serveNav(w, true);
  kit_.serveMount(t);
}

features::QuestView LevelActivity::questView(const World& w, const game::HostState& h) const {
  auto reader = w.reader();
  features::QuestView qv;
  qv.host = h;
  qv.character = w.character;
  qv.active = game::readActiveQuests(*w.memory, h.host);
  if (auto history = game::readQuestHistory(*w.memory, h.host)) {
    qv.finished = std::move(history->done);
    qv.failed = std::move(history->failed);
  }
  qv.npcs = reader.serviceNpcs(h);
  qv.items = reader.items(h);
  if (auto ti = reader.taskItems(h); ti && qv.items) qv.items->insert(qv.items->end(), ti->begin(), ti->end());
  qv.motion = reader.motion(h);
  qv.move = reader.moveOrder(h);
  qv.farmJump = kit_.farm().jumping();
  qv.worn = reader.equipment(h);
  if (qv.worn)
    qv.canFly = std::any_of(qv.worn->begin(), qv.worn->end(), [](const auto& i) { return i.slot == game::kFlightSlot; });
  qv.money = reader.money(h);
  qv.skills = reader.allSkills(h);
  qv.pets = reader.petCorral(h);
  qv.publicQuest = game::readPublicQuest(*w.memory);
  return qv;
}

void LevelActivity::tickQuest(const World& w, const features::QuestView& qv) {
  if (auto now = s_.clock.monoMs(); now - limitsMs_ >= 1000) limitsMs_ = now, teleports_.limits = kit_.teleportLimits(w);
  quest_.tick(qv);
  askPlanner(w, qv);
  if (quest_.refusals() != refusals_) {
    refusals_ = quest_.refusals();
    std::ofstream(skipsPath_) << quest_.skips().dump();
  }
  kit_.follow(questHunt_, quest_.hunt(), "quest");
}

void LevelActivity::askPlanner(const World& w, const features::QuestView& qv) {
  if (quest_.activeOnly()) return;  // the user picks the tasks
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
                                   {"character", {{"level", character->level}, {"class", game::className(kit_.classId())}}},
                                   {"candidates", list},
                                   {"active", active},
                                   {"refusals", quest_.refusalHistory()}});
  quest_.planRequested();
  s_.bus.emit(ev::QuestPlanRequested{planId_, static_cast<int>(cands.size()), character->level});
}

// tcg stop: everything that moves the character.
void LevelActivity::halt() {
  desk_.cancel("stopped");
  questWanted_ = farmWanted_ = false;
  quest_.stop();
  kit_.dropHunt(questHunt_, "stopped");
  jobHunt_.reset();
  kit_.nav().cancel();
  if (!s_.observe) s_.exec.stop();
}

std::optional<json> LevelActivity::handle(const Command& c, const World& w) {
  json ok = {{"type", "ok"}, {"error", ""}};
  if (c.type == "job.stop") {
    halt();
    return json{{"type", "ok"}};
  }
  if (c.type == "job.start" && farmWanted_) return json{{"type", "error"}, {"error", "Auto Farm is running: tcg stop ends it"}};
  const auto* host = w.host();
  if (c.type == "quest.state" && host) teleports_.limits = kit_.teleportLimits(w);
  bool asks = c.type == "quest.state" || c.type == "job.start";
  if (auto r = desk_.handle(c, w, asks && host ? std::optional(questView(w, *host)) : std::nullopt, questWanted_)) {
    if (desk_.guiding() && c.type == "job.start") {  // the trip has the character: nothing else moves it
      quest_.yield("a trip was asked for");
      kit_.dropHunt(questHunt_, "job");
    }
    return r;
  }
  if (queries_.owns(c.type))
    return host ? queries_.answer(c, w, questView(w, *host)) : json{{"type", "error"}, {"error", "not in world"}};
  if (c.type == "quest.start" || c.type == "quest.stop") {  // Auto Quest drives Auto Farm
    questWanted_ = c.type == "quest.start" && !s_.observe;
    if (questWanted_) {
      farmWanted_ = false;
      kit_.farm().stop("quest_started");
    } else if (!desk_.errand()) {
      quest_.stop();
      kit_.dropHunt(questHunt_, "quest_stopped");
    }
    return ok;
  }
  if (c.type == "farm.start" && desk_.busy()) return json{{"type", "error"}, {"error", "a job is running: tcg stop ends it"}};
  if (c.type == "farm.start" || c.type == "farm.stop") {
    farmWanted_ = c.type == "farm.start" && !s_.observe;
    if (farmWanted_ && c.req.value("here", false) && w.view.host) {
      kit_.farm().stop("ground_moved");
      // `monsters`: only these, for a party member who still needs them; none: whatever is worth fighting.
      std::set<std::uint32_t> only;
      for (const auto& id : c.req.value("monsters", json::array()))
        if (id.is_number_unsigned()) only.insert(id.get<std::uint32_t>());
      kit_.farm().setTargets(std::move(only));
      kit_.farm().setPatrol({});
      kit_.farm().setGround(w.view.host->position.x, w.view.host->position.z);
    } else if (farmWanted_) {            // a farm of anything: not the target list a `here` farm left behind
      kit_.farm().stop("ground_moved");  // both setters do nothing while it runs
      kit_.farm().setTargets({});
      kit_.farm().setPatrol({});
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
  desk_.describe(j);
}

void LevelActivity::describeQuests(const features::QuestView& qv, json& out) const {
  out["facts_loaded"] = quest_.factsLoaded();
  if (quest_.activeOnly()) {
    out["work"] = quest_.activeWork();
    return;
  }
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
}

void LevelActivity::onAiGone(const std::string& role) {
  if (role == "quest-planner") quest_.clearPlan(), lastPlanSig_.clear();  // back to the nearest task
}

}  // namespace tcg::daemon
