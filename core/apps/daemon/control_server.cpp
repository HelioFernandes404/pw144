#include "apps/daemon/control_server.h"

#include "features/booth.h"
#include "game/map_mines.h"
#include "game/market.h"
#include "game/quests.h"

#include <cmath>
#include <set>

namespace tcg::daemon {

using nlohmann::json;

namespace {

constexpr int kSocketProtocol = 1;

// An activity command sent to an Account in another mode.
std::optional<json> otherMode(const std::string& type) {
  auto error = [](const char* e) { return json{{"type", "error"}, {"error", e}}; };
  if (type == "quest.start" || type == "quest.stop" || type == "farm.start" || type == "farm.stop")
    return error("mode is not farm");
  if (type == "tk.start" || type == "tk.stop") return error("mode is not tk");
  if (type == "route.stop") return json{{"type", "ok"}};  // nothing to stop
  if (type == "route.start" || type == "route.layers") return error("mode is not gather");
  return std::nullopt;
}

}  // namespace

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
    auto reply = common(c, w);
    if (!reply) reply = activity_.handle(c, w);
    if (!reply) reply = otherMode(c.type);
    if (!reply) reply = json{{"type", "error"}, {"error", "unknown type " + c.type}};
    if (!reply->is_null()) server_.send(msg.client, reply->dump());
    if (c.type == "hello" && reply->contains("error")) server_.close(msg.client);
  }
  for (const auto& role : s_.ai.detach(server_.takeClosed())) activity_.onAiGone(role);
}

std::optional<json> ControlServer::common(const Command& c, const World& w) {
  const auto& req = c.req;
  const auto& type = c.type;
  if (type == "hello") {
    json reply = {{"type", "hello"}, {"protocol", kSocketProtocol}, {"account", s_.acc.id}};
    if (req.value("protocol", 0) != kSocketProtocol) {
      reply["error"] = "protocol mismatch";
      return reply;
    }
    s_.ai.attach(c.client, req.value("role", ""), req.value("name", ""));
    return reply;
  }
  if (type == "status") return json{{"type", "status"}, {"status", status_()}};
  if (type == "map.mines") {
    json out{{"type", "map.mines"}, {"host_mono_ms", s_.clock.monoMs()}};
    auto mm = w.memory && w.memory->ok() ? game::readMapMines(*w.memory, w.view.host ? w.view.host->world : 0) : std::nullopt;
    if (!mm) {
      out["error"] = "memory not readable";
    } else {
      json list = json::array();
      for (auto& e : mm->mines) list.push_back({e.x, e.z, e.tid, e.deadlineMs});
      out.update({{"valid", mm->valid},
                  {"world_id", mm->worldId},
                  {"current_world", mm->currentWorld},
                  {"last_frame_ms", mm->lastFrameMs},
                  {"last_request_ms", mm->lastRequestMs},
                  {"count", mm->mines.size()},
                  {"mines", list}});
    }
    return out;
  }
  if (type == "map.request") {
    bool sent =
        s_.exec.requestMapMines(req.value("x_min", 0), req.value("z_min", 0), req.value("x_max", 0), req.value("z_max", 0));
    return json{{"type", "map.request"}, {"sent", sent}};
  }
  if (type == "market.search") {  // TC144 busca: results read with market.results
    std::vector<std::uint32_t> tids;
    for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
    bool sent = w.view.host.has_value() && s_.exec.marketSearch(req.value("mode", 2), tids);
    return json{{"type", "market.search"}, {"sent", sent}};
  }
  if (type == "market.results") {
    json out{{"type", "market.results"}};
    auto r = w.memory ? game::readMarketResults(*w.memory) : std::nullopt;
    if (!r) {
      out["error"] = "memory not readable";
    } else {
      std::vector<std::uint32_t> tids;
      for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
      json list = json::array();
      for (auto& offer : game::bestOffers(r->offers, r->mode, tids))
        list.push_back({{"price", offer.price},
                        {"units", offer.units},
                        {"shop", offer.shop},
                        {"owner", offer.owner},
                        {"tid", offer.tid},
                        {"x", offer.x},
                        {"z", offer.z},
                        {"map", {std::lround(offer.x / 10 + 400), std::lround(offer.z / 10 + 550)}}});
      out.update({{"mode", r->mode}, {"state", r->state}, {"seq", r->seq}, {"offers", list}});
    }
    return out;
  }
  if (type == "quest.list") return questList(w);
  if (type == "move.to") {  // debug: only with the activity stopped
    bool ok = !activity_.drivesCharacter() && w.view.host.has_value();
    if (ok) s_.exec.moveTo({req.value("x", 0.0F), req.value("y", w.view.host->position.y), req.value("z", 0.0F)});
    return json{{"type", "move.to"}, {"sent", ok}};
  }
  if (type == "payload.cmd") {  // debug: raw Payload verb, activity stopped only
    bool sent = !activity_.drivesCharacter() && s_.exec.raw(req.value("line", std::string{}));
    return json{{"type", "payload.cmd"}, {"sent", sent}};
  }
  if (type == "mem.read") {  // debug: raw read for live RE (tcg peek)
    auto addr = req.value("addr", std::uint32_t{0});
    auto len = std::min<std::size_t>(req.value("len", std::size_t{64}), 4096);
    std::vector<std::byte> buf(len);
    json r{{"type", "mem.read"}, {"addr", addr}};
    if (w.memory && w.memory->read(addr, buf)) {
      static constexpr char kHex[] = "0123456789abcdef";
      std::string hex;
      for (auto b : buf) {
        auto v = std::to_integer<unsigned>(b);
        hex += kHex[v >> 4];
        hex += kHex[v & 15];
      }
      r["hex"] = hex;
      if (w.view.host) r["host"] = w.view.host->host;
    } else {
      r["error"] = "unreadable";
    }
    return r;
  }
  if (type == "booth.open") {  // a player booth: the NPC hello on its owner (re/notes/booth.md)
    auto owner = req.value("owner", std::uint32_t{0});
    bool sent = owner != 0 && !activity_.drivesCharacter();
    if (sent) {
      s_.exec.dialogCommand("Win_PShop2", "IDCANCEL");  // the booth open now: it holds the character still
      sent = s_.exec.npcHello(owner);
    }
    return json{{"type", "booth.open"}, {"sent", sent}};
  }
  if (type == "booth.sell") {  // sell our pack to the open booth's wanted list (re/notes/booth.md)
    json out{{"type", "booth.sell"}, {"sent", false}};
    const auto* host = w.host();
    auto booth = host ? w.reader().otherBooth(*host) : std::nullopt;
    auto crc = host ? w.reader().boothCrc(*host) : std::nullopt;
    auto pack = host ? w.reader().items(*host) : std::nullopt;
    auto money = host ? w.reader().money(*host) : std::nullopt;
    if (!booth || !crc || !pack || activity_.drivesCharacter()) {
      out["error"] = activity_.drivesCharacter() ? "activity running" : "unreadable";
      return out;
    }
    std::set<std::uint32_t> only;
    for (const auto& t : req.value("tids", json::array())) only.insert(t.get<std::uint32_t>());
    auto plan = features::planBoothSale(*booth, *pack, only);
    std::vector<std::array<std::uint32_t, 4>> entries;
    json lines = json::array();
    long long total = 0;
    for (const auto& p : plan) {
      entries.push_back({p.tid, static_cast<std::uint32_t>(p.boothSlot), static_cast<std::uint32_t>(p.packSlot),
                         static_cast<std::uint32_t>(p.count)});
      lines.push_back({{"tid", p.tid}, {"pack_slot", p.packSlot}, {"count", p.count}, {"price", p.price}});
      total += static_cast<long long>(p.count) * p.price;
    }
    out["items"] = lines;
    out["expected"] = total;
    out["money_before"] = money.value_or(-1);
    if (entries.empty()) return out;
    out["sent"] = s_.exec.boothSell(*crc, entries);
    return out;
  }
  if (type == "booth.read") {
    json out{{"type", "booth.read"}};
    const auto* host = w.host();
    auto b = host ? w.reader().otherBooth(*host) : std::nullopt;
    if (!b) {
      out["error"] = "unreadable";
      return out;
    }
    auto list = [](const std::vector<game::BoothItem>& items) {
      json a = json::array();
      for (const auto& i : items) a.push_back({{"slot", i.slot}, {"tid", i.tid}, {"count", i.count}, {"price", i.price}});
      return a;
    };
    out["selling"] = list(b->selling);
    out["money"] = w.reader().money(*host).value_or(-1);
    out["buying"] = list(b->buying);
    return out;
  }
  if (type == "relog") {
    session_.requestRelog("cli");
    return json{{"type", "ok"}};
  }
  if (type == "challenge.answer" && s_.ai.isSolver(c.client)) {
    challenge_.onAnswer(req.value("challenge_id", ""), req.value("attempt", 0), req.value("code", ""), req.value("model", ""),
                        req.value("latency_ms", std::int64_t{0}));
    return json();
  }
  if (type == "challenge.error" && s_.ai.isSolver(c.client)) {
    challenge_.onError(req.value("challenge_id", ""), req.value("attempt", 0), req.value("model", ""), req.value("error", ""));
    return json();
  }
  if (type == "event") {
    // Solver/app events go to the single log, but only if declared in events.toml.
    auto name = req.value("event", "");
    if (!observability::isKnownEvent(name)) return json{{"type", "error"}, {"error", "unknown event " + name}};
    s_.bus.publish(name, req.value("component", "ai"), req.value("fields", json::object()));
    return json();
  }
  return std::nullopt;
}

// Active tasks with objectives, finished ids; Auto Quest adds its candidates and rejections.
json ControlServer::questList(const World& w) const {
  json out{{"type", "quest.list"}};
  const auto& host = w.view.host;
  auto active = w.memory && host ? game::readActiveQuests(*w.memory, host->host) : std::nullopt;
  auto finished = w.memory && host ? game::readFinishedQuests(*w.memory, host->host) : std::nullopt;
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
  if (finished) out["finished"] = *finished;
  out["npcs"] = json::array();
  features::QuestView qv{host, w.character, active, finished, std::nullopt, std::nullopt, std::nullopt};
  activity_.describeQuests(qv, out);
  return out;
}

}  // namespace tcg::daemon
