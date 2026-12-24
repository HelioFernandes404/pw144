#include "apps/daemon/job_desk.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;
using features::Errand;
using features::GuidedTrip;
using Report = features::QuestEngine::ErrandReport::State;

namespace {

constexpr std::int64_t kSettleMs = 2000;  // the reward reaches the bag after the Task leaves the list
constexpr std::size_t kPast = 20;

std::map<std::uint32_t, int> bagOf(const features::QuestView& v) {
  std::map<std::uint32_t, int> out;
  if (v.items)
    for (const auto& i : *v.items) out[i.tid] += i.count;
  return out;
}

const char* kindName(Errand::Kind k) {
  switch (k) {
    case Errand::Kind::Accept: return "accept";
    case Errand::Kind::Deliver: return "deliver";
    case Errand::Kind::Do: return "do";
  }
  return "?";
}

}  // namespace

JobDesk::JobDesk(const Services& s, LevelKit& kit, features::QuestEngine& quest, TeleportFacts& teleports,
                 const WorldFacts& facts)
    : s_(s),
      kit_(kit),
      quest_(quest),
      teleports_(teleports),
      teleportsDefault_(teleports.allowed),
      trip_({.calmMs = s.acc.questResumeDelayMs}, kit.nav(), s.clock),
      visit_(quest.config().service, trip_, s.exec, s.clock),
      near_(kit.questData()),
      facts_(facts),
      choicesPath_(s.acc.runDir / "quest-choices.json") {
  near_.teleportRoute = quest.config().teleportRoute;
  near_.crossable = {};
  near_.mobSpawns.clear();
  std::ifstream in(choicesPath_);
  auto saved = in ? json::parse(in, nullptr, false) : json();
  if (saved.is_array())
    for (const auto& c : saved)
      if (c.is_array() && c.size() == 2 && c[0].is_number_unsigned() && c[1].is_number_unsigned())
        quest_.choose(c[0].get<std::uint32_t>(), c[1].get<std::uint32_t>());
}

bool JobDesk::errand() const {
  auto st = quest_.errand().state;
  return busy() && !trip_.active() && (st == Report::Running || st == Report::Paused);
}

// ---------------------------------------------------------------- names

std::string JobDesk::mobName(std::uint32_t tid) const {
  auto it = kit_.monsters().find(tid);
  return it == kit_.monsters().end() ? "" : it->second.name;
}

std::uint32_t JobDesk::npcByName(const std::string& name, const platform::Vec3& here, json& err) const {
  return facts_.byName(facts_.npcNames(), quest_.config().npcSpawns, name, here, err);
}

std::uint32_t JobDesk::mobByName(const std::string& name, const platform::Vec3& here, json& err) const {
  std::unordered_map<std::uint32_t, std::string> names;
  for (const auto& [tid, m] : kit_.monsters()) names[tid] = m.name;
  return facts_.byName(names, quest_.config().mobSpawns, name, here, err);
}

// ---------------------------------------------------------------- the state

json JobDesk::workJson(const features::ActiveWork& w, const View& v) const {
  using State = features::ActiveWork::State;
  const char* state = w.state == State::Ready ? "ready" : w.state == State::Blocked ? "blocked" : "working";
  json e{{"task", w.root},
         {"step", w.task},
         {"name", w.name},
         {"state", state},
         {"doing", activeStateName(w.state)},
         {"exp", quest_.expOf(w.root)}};
  if (!w.reason.empty()) e["reason"] = w.reason;
  const auto* q = v.active ? features::findActive(*v.active, w.task) : nullptr;
  if (w.tid) {
    bool npc = q && w.tid == q->deliverNpc;
    e["next"] = {{npc ? "npc" : "monster", w.tid}, {"name", npc ? facts_.npcName(w.tid) : mobName(w.tid)}};
  }
  if (w.distanceM >= 0 || w.at.x != 0) {
    e["next"]["map"] = mapPoint(w.at.x, w.at.z);
    if (v.host) e["next"]["distance_m"] = std::round(features::distanceTo(v.host->position, w.at));
  }
  if (q)
    for (const auto& m : q->monsters) {
      json k{{"monster", m.tid}, {"name", mobName(m.tid)}};
      if (m.dropItem)
        k.update({{"item", m.dropItem},
                  {"have", v.items ? features::itemCount(m.dropItem, *v.items) : 0},
                  {"wanted", std::max(m.dropWanted, 1)}});
      else
        k.update({{"killed", m.killed}, {"wanted", m.wanted}});
      e["kills"].push_back(std::move(k));
    }
  for (std::size_t i = 0; i < w.choices.size(); ++i) {
    json items = json::array();
    for (const auto& it : w.choices[i].items) items.push_back(facts_.itemJson(it.tid, it.count));
    e["choices"].push_back({{"choice", i}, {"items", items}, {"random", w.choices[i].random}});
  }
  if (w.teleport) e["teleport"] = facts_.routeJson(*w.teleport);
  return e;
}

json JobDesk::questState(const View& v, bool questMode) {
  json out{{"type", "quest.state"}, {"quest_mode", questMode}, {"hand_in", quest_.config().handIn ? "auto" : "user"}};
  if (v.character) {
    int need = facts_.expToLeave(v.character->level);
    out.update({{"level", v.character->level}, {"exp", v.character->exp}});
    if (need > 0) out["exp_to_level"] = std::max(0, need - v.character->exp);
  }
  if (v.host) out["map"] = mapPoint(v.host->position.x, v.host->position.z);
  out["phase"] = features::QuestEngine::phaseName(quest_.phase());
  out["recoveries"] = kit_.nav().recoveries();
  out["flying"] = kit_.nav().flying();
  if (!quest_.only().empty()) out["only"] = quest_.only();
  if (v.active) {  // else no "tasks": unreadable, not empty
    quest_.look(v);
    out["tasks"] = json::array();
    for (const auto& w : quest_.works()) out["tasks"].push_back(workJson(w, v));
  }
  describe(out);
  return out;
}

// ---------------------------------------------------------------- jobs

json JobDesk::jobJson(const Job& j) const {
  auto end = j.running() ? s_.clock.monoMs() : j.endMs;
  json out{{"id", j.id}, {"kind", j.kind}, {"what", j.what}, {"state", j.state}, {"seconds", (end - j.startMs) / 1000}};
  if (!j.reason.empty()) out["reason"] = j.reason;
  if (!j.result.is_null()) out["result"] = j.result;
  return out;
}

void JobDesk::describe(json& status) const {
  if (job_.id > 0) status["job"] = jobJson(job_);
}

void JobDesk::open(const std::string& kind, json what, const View& v) {
  if (job_.id > 0) past_.push_back(job_);
  if (past_.size() > kPast) past_.erase(past_.begin());
  job_ = Job{};
  job_.id = ++lastId_;
  job_.kind = kind;
  job_.what = std::move(what);
  job_.startMs = s_.clock.monoMs();
  if (v.character) job_.level = v.character->level, job_.exp = v.character->exp;
  job_.bag = bagOf(v);
  money_ = v.money;
  pending_.reset();
  s_.bus.emit(ev::JobStarted{job_.id, kind, job_.what.dump()});
}

void JobDesk::close(const std::string& state, const std::string& reason) {
  if (!busy()) return;
  job_.state = state;
  job_.reason = reason;
  job_.endMs = s_.clock.monoMs();
  pending_.reset();
  kill_.reset();
  learn_.reset();
  event_.reset();
  hatch_.reset();
  teleports_.allowed = teleportsDefault_;
  kit_.nav().allowTeleports(teleportsDefault_);
  s_.bus.emit(ev::JobEnded{job_.id, job_.kind, state, reason});
}

void JobDesk::cancel(const std::string& reason) {
  if (!busy()) return;
  visit_.active() ? visit_.cancel() : trip_.cancel();
  quest_.endErrand();
  close("cancelled", reason);
}

void JobDesk::setPaused(bool paused, const std::string& reason) {
  job_.state = paused ? "paused" : "running";
  job_.reason = paused ? reason : "";
}

void JobDesk::tick(const View& v) {
  if (!busy() || !v.host) return;
  if (kill_) return tickKill();
  if (event_) return tickEvent(v);
  if (learn_) return tickLearn(v);
  if (hatch_) return tickHatch(v);
  if (visit_.active()) return tickShop(v);
  if (trip_.active()) return tickTrip(v);
  if (pending_) {
    if (auto r = pending_->outcome(v)) {
      job_.result = std::move(*r);
      close("done", "");
    } else if (s_.clock.monoMs() > pending_->untilMs) {
      close("failed", std::string(pending_->failure));
    }
    return;
  }
  auto r = quest_.errand();
  if (r.state == Report::Failed) return close("failed", r.reason);
  if (r.state != Report::Done) return setPaused(r.state == Report::Paused, r.reason);
  settle(v);
}

void JobDesk::tickTrip(const View& v) {
  if (!v.host) return;
  auto st = trip_.tick({v.host->position, v.motion}, v.move);
  const auto& p = v.host->position;
  job_.result = {{"map", mapPoint(p.x, p.z)}, {"left_m", std::round(game::distance2d(p, trip_.destination()))}};
  if (v.money && money_ && *v.money != *money_) job_.result["gold_spent"] = *money_ - *v.money;
  if (st == GuidedTrip::State::Arrived) return close("done", "");
  if (st == GuidedTrip::State::Failed) return close("failed", trip_.reason());
  setPaused(st == GuidedTrip::State::Paused, trip_.reason());
}

// The Task is done: what it brought, once the reward has reached the bag.
void JobDesk::settle(const View& v) {
  auto now = s_.clock.monoMs();
  if (job_.settleMs < 0) job_.settleMs = now;
  if (now - job_.settleMs < kSettleMs || !v.character || !v.items) return;
  json gained = json::array();
  for (const auto& [tid, n] : bagOf(v)) {
    auto had = job_.bag.find(tid);
    if (int more = n - (had == job_.bag.end() ? 0 : had->second); more > 0) gained.push_back(facts_.itemJson(tid, more));
  }
  int gain = v.character->exp - job_.exp;
  for (int l = job_.level; l < v.character->level; ++l) gain += facts_.expToLeave(l);
  job_.result = {{"level", v.character->level},
                 {"level_before", job_.level},
                 {"exp", v.character->exp},
                 {"exp_gained", gain},
                 {"items_gained", gained}};
  close("done", "");
}

std::optional<features::QuestPoint> JobDesk::npcPoint(const json& req, const View& v, json& what, json& err) {
  if (!v.host) return std::nullopt;
  std::uint32_t tid = 0;
  if (req.contains("task")) {
    auto root = quest_.rootOf(req.value("task", 0U));
    quest_.look(v);
    for (const auto& w : quest_.works())  // active: where its next step is, a monster's spawn included
      if (w.root == root && (w.tid || w.at.x != 0)) {
        what.update({{"task", root}, {"tid", w.tid}});
        return w.at;
      }
    for (const auto& t : quest_.config().catalog)
      if (t.id == root) tid = t.giverNpc;
    what["task"] = root;
    if (!tid) err = socketError("the Task has no NPC to go to");
  } else if (req["npc"].is_number_unsigned()) {
    tid = req["npc"].get<std::uint32_t>();
  } else {
    tid = npcByName(req["npc"].is_string() ? req["npc"].get<std::string>() : "", v.host->position, err);
  }
  if (!tid) return std::nullopt;
  what.update({{"npc", tid}, {"name", facts_.npcName(tid)}});
  auto it = quest_.config().npcSpawns.find(tid);
  if (it == quest_.config().npcSpawns.end() || it->second.empty()) return err = socketError("npc_unknown"), std::nullopt;
  return *std::min_element(it->second.begin(), it->second.end(), [&](const auto& a, const auto& b) {
    return features::distanceTo(v.host->position, a) < features::distanceTo(v.host->position, b);
  });
}

json JobDesk::startTrip(const json& req, const World& w, const View& v) {
  if (!v.host) return socketError("not in world");
  const auto& p = v.host->position;
  json what = json::object(), err;
  std::optional<features::QuestPoint> to;
  if (req.contains("npc") || req.contains("task"))
    to = npcPoint(req, v, what, err);
  else if (req.contains("x") && req.contains("z") && req["x"].is_number() && req["z"].is_number())
    to = features::QuestPoint{req["x"].get<float>(), 0, req["z"].get<float>()};
  else
    err = socketError("go needs x and z, npc or task");
  if (!to) return err;
  auto mode = req.value("fly", false)    ? GuidedTrip::Mode::Fly
              : req.value("walk", false) ? GuidedTrip::Mode::Walk
                                         : GuidedTrip::Mode::Auto;
  if (mode == GuidedTrip::Mode::Fly && !v.canFly) return socketError("no flight item is worn");
  bool flies = mode != GuidedTrip::Mode::Walk && v.canFly;
  features::QuestPoint here{p.x, p.y, p.z};
  bool teleport = req.value("teleport", false);
  if (!flies && !teleport && mode != GuidedTrip::Mode::Walk)
    if (auto limits = kit_.teleportLimits(w))
      if (auto route = kit_.teleportRoute(here, *to, *limits)) {
        auto e = socketError("needs_teleport");
        e["teleport"] = facts_.routeJson(*route);
        return e;
      }
  const auto& c = quest_.config();
  if (!flies && !teleport && c.reachable && !c.reachable(here, *to) && !(c.crossable && c.crossable(here, *to)))
    return socketError(c.deciding && c.deciding() ? "searching for a way there: ask again in some seconds" : "unreachable");
  what.update({{"map", mapPoint(to->x, to->z)}, {"by", flies ? "flight" : "foot"}});
  open("go", std::move(what), v);
  kit_.nav().allowTeleports(teleport);
  trip_.start({to->x, to->y, to->z}, teleport ? GuidedTrip::Mode::Walk : mode, v.canFly);
  return opened();
}

json JobDesk::startTeleport(const json& req, const World& w, const View& v) {
  auto limits = kit_.teleportLimits(w);
  if (!v.host || !limits) return socketError("the waypoints are not readable now");
  auto wanted = req["to"].is_string() ? plainText(req["to"].get<std::string>()) : "";
  auto index = req["to"].is_number_unsigned() ? req["to"].get<std::uint32_t>() : 0;
  std::vector<const game::Waypoint*> found;
  for (auto id : limits->activated) {
    const auto* wp = kit_.teleports().waypoint(id);
    if (!wp) continue;
    auto name = plainText(wp->name);
    if (id == index || (!wanted.empty() && name == wanted)) {
      found = {wp};
      break;
    }
    if (!wanted.empty() && name.find(wanted) != std::string::npos) found.push_back(wp);
  }
  if (found.empty()) return socketError("no activated waypoint of that name: tcg teleport list");
  if (found.size() > 1) {
    auto e = socketError("more than one waypoint matches");
    for (const auto* wp : found) e["candidates"].push_back({{"index", wp->id}, {"name", wp->name}});
    return e;
  }
  const auto& to = *found.front();
  const auto& p = v.host->position;
  auto route = kit_.teleportRoute({p.x, p.y, p.z}, {to.x, to.y, to.z}, *limits);
  if (!route) return socketError("no teleport route worth it from here, or not enough gold: tcg go");
  json what{{"to", to.name}, {"map", mapPoint(to.x, to.z)}, {"route", facts_.routeJson(*route)}, {"fee", route->fee}};
  if (req.value("dry_run", false)) return {{"type", "dry_run"}, {"what", what}, {"gold", limits->money}};
  open("teleport", std::move(what), v);
  kit_.nav().allowTeleports(true);
  trip_.start({to.x, to.y, to.z}, GuidedTrip::Mode::Walk, false);
  return opened();
}

json JobDesk::startErrand(const json& req, const View& v) {
  static const std::map<std::string, Errand::Kind> kKinds{
      {"accept", Errand::Kind::Accept}, {"deliver", Errand::Kind::Deliver}, {"do", Errand::Kind::Do}};
  auto kind = kKinds.find(req.value("kind", ""));
  if (kind == kKinds.end()) return socketError("unknown kind of job");
  if (!quest_.activeOnly()) return socketError("needs [quest] active_only");
  if (!quest_.factsLoaded()) return socketError("the Client has not loaded the Tasks yet");
  auto id = quest_.rootOf(req.value("task", 0U));
  if (!id) return socketError("which Task?");
  if (req.contains("choice") && req["choice"].is_number_unsigned()) quest_.choose(id, req["choice"].get<std::uint32_t>());
  std::string name;
  for (const auto& t : quest_.config().catalog)
    if (t.id == id) name = t.name;
  open(kindName(kind->second), {{"task", id}, {"name", name}}, v);
  teleports_.allowed = req.value("teleport", false);
  kit_.nav().allowTeleports(teleports_.allowed);
  quest_.run({kind->second, id});
  return opened();
}

json JobDesk::start(const json& req, const World& w, const View& v) {
  if (s_.observe) return socketError("read-only Daemon");
  if (busy()) {
    auto e = socketError("a job is running: tcg stop ends it");
    e["job"] = jobJson(job_);
    return e;
  }
  auto kind = req.value("kind", "");
  static const std::set<std::string> kDry{"teleport", "equip", "use", "points", "buy", "kill", "learn", "hatch"};
  if (req.value("dry_run", false) && !kDry.contains(kind)) return socketError("that job has no dry run");
  if (kind == "go") return startTrip(req, w, v);
  if (kind == "teleport") return req.contains("to") ? startTeleport(req, w, v) : socketError("teleport where?");
  if (kind == "equip") return startEquip(req, w, v);
  if (kind == "use") return startUse(req, w, v);
  if (kind == "points") return startPoints(req, v);
  if (kind == "buy") return startBuy(req, w, v);
  if (kind == "kill") return startKill(req, v);
  if (kind == "event") return startEvent(req, v);
  if (kind == "learn") return startLearn(req, v);
  if (kind == "hatch") return startHatch(req, w, v);
  return startErrand(req, v);
}

std::optional<json> JobDesk::handle(const Command& c, const World& w, const std::optional<View>& qv, bool questMode) {
  if (c.type == "job.status") {
    int id = c.req.value("id", 0);
    if (job_.id == 0) return socketError("no job yet");
    if (!id || id == job_.id) return json{{"type", "job"}, {"job", jobJson(job_)}};
    for (const auto& j : past_)
      if (j.id == id) return json{{"type", "job"}, {"job", jobJson(j)}};
    return socketError("unknown job");
  }
  if (c.type == "quest.only") {
    if (!quest_.activeOnly()) return socketError("needs [quest] active_only");
    std::set<std::uint32_t> only;
    for (const auto& id : c.req.value("tasks", json::array()))
      if (id.is_number_unsigned()) only.insert(id.get<std::uint32_t>());
    quest_.setOnly(only);
    return json{{"type", "ok"}, {"only", only}};
  }
  if (c.type == "quest.choose") {
    if (!c.req.contains("task") || !c.req.contains("choice") || !c.req["task"].is_number_unsigned() ||
        !c.req["choice"].is_number_unsigned())
      return socketError("quest.choose needs task and choice");
    quest_.choose(c.req["task"].get<std::uint32_t>(), c.req["choice"].get<std::uint32_t>());
    std::ofstream(choicesPath_) << json(quest_.chosen()).dump();
    return json{{"type", "ok"}};
  }
  if (c.type != "job.start" && c.type != "quest.state") return std::nullopt;
  if (!qv) return socketError("not in world");
  return c.type == "job.start" ? start(c.req, w, *qv) : questState(*qv, questMode);
}

}  // namespace tcg::daemon
