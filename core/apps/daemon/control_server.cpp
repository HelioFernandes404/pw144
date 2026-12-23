#include "apps/daemon/control_server.h"

#include "game/quests.h"

namespace tcg::daemon {

using nlohmann::json;

namespace {

constexpr int kSocketProtocol = 1;

// An activity command sent to an Account in another mode.
std::optional<json> otherMode(const std::string& type) {
  auto error = [](const char* e) { return json{{"type", "error"}, {"error", e}}; };
  if (type == "quest.start" || type == "quest.stop" || type == "farm.start" || type == "farm.stop" || type == "quest.state" ||
      type == "quest.only" || type == "quest.rewards" || type == "quest.why" || type == "quest.suggest" || type == "char.state" ||
      type == "teleport.list" || type == "npc.list" || type == "npc.shop" || type == "mobs.list" || type == "skill.list" ||
      type == "quest.choose" || type.rfind("job.", 0) == 0)
    return error("mode is not farm");
  if (type == "tk.start" || type == "tk.stop") return error("mode is not tk");
  if (type == "route.stop") return json{{"type", "ok"}};  // nothing to stop
  if (type == "route.start" || type == "route.layers") return error("mode is not gather");
  return std::nullopt;
}

}  // namespace

ControlServer::ControlServer(platform::UnixServer& server, const Services& s, features::SessionSupervisor& session,
                             features::ChallengeCoordinator& challenge, Activity& activity, StatusFn status)
    : server_(server), s_(s), session_(session), challenge_(challenge), activity_(activity), status_(std::move(status)) {
  auto busy = [this] { return activity_.drivesCharacter(); };
  addOwnCommands();
  addMapCommands(table_, s_);
  addMarketCommands(table_, s_);
  addBoothCommands(table_, s_, busy);
  addPartyCommands(table_, s_);
  addDebugCommands(table_, s_, busy);
}

void ControlServer::serve(const World& w, int waitMs) {
  for (auto& msg : server_.poll(waitMs)) {
    json req;
    try {
      req = json::parse(msg.line);
    } catch (...) {
      server_.send(msg.client, json{{"type", "error"}, {"error", "invalid json"}}.dump());
      continue;
    }
    Command c{msg.client, req.value("type", ""), req};
    auto known = table_.find(c.type);
    auto reply = known != table_.end() ? known->second(c, w) : std::nullopt;
    if (!reply) reply = activity_.handle(c, w);
    if (!reply) reply = otherMode(c.type);
    if (!reply) reply = json{{"type", "error"}, {"error", "unknown type " + c.type}};
    if (!reply->is_null()) server_.send(msg.client, reply->dump());
    if (c.type == "hello" && reply->contains("error")) server_.close(msg.client);
  }
  for (const auto& role : s_.ai.detach(server_.takeClosed())) activity_.onAiGone(role);
}

Reply ControlServer::hello(const Command& c) {
  json reply = {{"type", "hello"}, {"protocol", kSocketProtocol}, {"account", s_.acc.id}};
  if (c.req.value("protocol", 0) != kSocketProtocol) {
    reply["error"] = "protocol mismatch";
    return reply;
  }
  s_.ai.attach(c.client, c.req.value("role", ""), c.req.value("name", ""));
  return reply;
}

void ControlServer::addOwnCommands() {
  table_["hello"] = [this](const Command& c, const World&) { return hello(c); };
  table_["status"] = [this](const Command&, const World&) -> Reply { return json{{"type", "status"}, {"status", status_()}}; };
  table_["quest.list"] = [this](const Command&, const World& w) -> Reply { return questList(w); };
  table_["relog"] = [this](const Command&, const World&) -> Reply {
    session_.requestRelog("cli");
    return json{{"type", "ok"}};
  };
  table_["challenge.answer"] = [this](const Command& c, const World&) -> Reply {
    if (!s_.ai.isSolver(c.client)) return std::nullopt;
    challenge_.onAnswer(c.req.value("challenge_id", ""), c.req.value("attempt", 0), c.req.value("code", ""),
                        c.req.value("model", ""), c.req.value("latency_ms", std::int64_t{0}));
    return json();
  };
  table_["challenge.error"] = [this](const Command& c, const World&) -> Reply {
    if (!s_.ai.isSolver(c.client)) return std::nullopt;
    challenge_.onError(c.req.value("challenge_id", ""), c.req.value("attempt", 0), c.req.value("model", ""),
                       c.req.value("error", ""));
    return json();
  };
  table_["event"] = [this](const Command& c, const World&) -> Reply {
    // Solver/app events go to the single log, but only if declared in events.toml.
    auto name = c.req.value("event", "");
    if (!observability::isKnownEvent(name)) return json{{"type", "error"}, {"error", "unknown event " + name}};
    s_.bus.publish(name, c.req.value("component", "ai"), c.req.value("fields", json::object()));
    return json();
  };
}

// Active tasks with objectives, finished ids; Auto Quest adds its candidates and rejections.
json ControlServer::questList(const World& w) const {
  json out{{"type", "quest.list"}};
  const auto& host = w.view.host;
  auto active = w.memory && host ? game::readActiveQuests(*w.memory, host->host) : std::nullopt;
  auto history = w.memory && host ? game::readQuestHistory(*w.memory, host->host) : std::nullopt;
  std::optional<std::set<std::uint32_t>> finished;
  if (history) finished = history->done;
  if (!active) {
    out["error"] = "unreadable";
    return out;
  }
  out["active"] = json::array();
  for (auto& q : *active) {
    json mons = json::array();
    for (auto& mw : q.monsters)
      mons.push_back({{"tid", mw.tid},
                      {"wanted", mw.wanted},
                      {"killed", mw.killed},
                      {"drop_item", mw.dropItem},
                      {"drop_wanted", mw.dropWanted}});
    out["active"].push_back({{"id", q.id},
                             {"name", q.name},
                             {"parent", q.parent},
                             {"child", q.child},
                             {"method", q.method},
                             {"giver_npc", q.giverNpc},
                             {"deliver_npc", q.deliverNpc},
                             {"level", {q.levelMin, q.levelMax}},
                             {"monsters", mons}});
  }
  if (history) out["finished"] = history->done, out["failed"] = history->failed;
  out["npcs"] = json::array();  // service NPCs the Client has loaded
  auto npcs = w.reader().serviceNpcs(*host);
  if (npcs)
    for (const auto& n : *npcs) out["npcs"].push_back({{"id", n.id}, {"tid", n.tid}, {"x", n.position.x}, {"z", n.position.z}});
  features::QuestView qv;
  qv.host = host;
  qv.character = w.character;
  qv.active = std::move(active);
  qv.finished = std::move(finished);
  if (history) qv.failed = history->failed;
  activity_.describeQuests(qv, out);
  return out;
}

}  // namespace tcg::daemon
