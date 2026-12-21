// tcg: command line for humans and AI agents. Every command prints JSON on stdout.
//   tcg status [--account N]                 live state from the Daemon socket
//   tcg booth [--owner ID]                   open a player booth (owner = market search owner), read it
//   tcg booth-sell --owner ID [--item T,..]  sell our pack to that booth's wanted list
//   tcg stats [--account N] [--hours H]      aggregates from the event log (no Daemon needed)
//   tcg relog | route-start | route-stop | farm-start | farm-stop | tk-start | tk-stop [--account N]
//   tcg prepare-client [--account N]         build/refresh the Account's Client copy
//   tcg read-state --pid P                   one memory read (host, action, Mines)
//   tcg dump --pid P --out FILE              full memory dump (zstd)
//   tcg dump-info FILE                       regions of a dump
//   tcg pck list FILE | pck extract FILE PATH OUT | pck replace FILE OUT PATH=LOCAL...
//   common: --root DIR (repository root, default cwd), --config FILE
#include "config/config.h"
#include "features/hunting_grounds.h"
#include "game/client_prep.h"
#include "game/mobs.h"
#include "game/pck.h"
#include "game/reader.h"
#include "platform/dump.h"
#include "platform/files.h"
#include "platform/unix_socket.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

struct Args {
  std::vector<std::string> positional;
  std::map<std::string, std::string> flags;
  std::string flag(const std::string& k, const std::string& def = "") const {
    auto it = flags.find(k);
    return it == flags.end() ? def : it->second;
  }
};

Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    std::string s = argv[i];
    if (s.rfind("--", 0) == 0) {
      std::string k = s.substr(2);
      if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0)
        a.flags[k] = argv[++i];
      else
        a.flags[k] = "1";
    } else {
      a.positional.push_back(s);
    }
  }
  return a;
}

tcg::config::AccountConfig account(const Args& a) {
  fs::path root = a.flag("root", fs::current_path().string());
  fs::path file = a.flag("config");
  if (file.empty()) file = root / "config" / "accounts" / (a.flag("account", "1") + ".toml");
  return tcg::config::loadAccount(file, root);
}

int print(const json& j) {
  std::cout << j.dump(2) << "\n" << std::flush;
  return j.contains("error") ? 1 : 0;
}

json ask(const tcg::config::AccountConfig& c, const json& req) {
  try {
    tcg::platform::UnixClient cli(c.socketPath);
    cli.send(json{{"type", "hello"}, {"protocol", 1}, {"role", "cli"}}.dump());
    cli.readLine(3000);
    cli.send(req.dump());
    auto line = cli.readLine(5000);
    if (line.empty()) return {{"error", "no reply from Daemon"}};
    return json::parse(line);
  } catch (const std::exception& e) {
    return {{"error", std::string("Daemon not reachable: ") + e.what()}};
  }
}

json stats(const tcg::config::AccountConfig& c, double hours) {
  auto cutoff = tcg::platform::isoUtc(tcg::platform::SystemClock().epochMs() - static_cast<std::int64_t>(hours * 3600'000));
  json byMaterial = json::object(), failReasons = json::object(), challenges = json::object(), disconnects = json::object();
  json gone = json::object(), respawn = json::object(), aiCalls = json::object(), nav = json::object();
  int gathered = 0, failed = 0, sessions = 0, incidents = 0;
  int tkCycles = 0, tkSeconds = 0;
  std::int64_t tkExp = 0;
  json tkStops = json::object();
  std::string first, last;
  std::vector<fs::path> files;
  std::error_code ec;
  for (auto& f : fs::directory_iterator(c.runDir, ec))
    if (f.path().filename().string().rfind("events-", 0) == 0) files.push_back(f.path());
  std::sort(files.begin(), files.end());
  for (auto& f : files) {
    std::ifstream in(f);
    std::string line;
    while (std::getline(in, line)) {
      json e;
      try {
        e = json::parse(line);
      } catch (...) {
        continue;
      }
      auto ts = e.value("ts", "");
      if (ts < cutoff) continue;
      if (first.empty()) first = ts;
      last = ts;
      auto name = e.value("event", "");
      if (name == "gathering.gathered") {
        ++gathered;
        auto key = e.value("name", "?");
        byMaterial[key] = byMaterial.value(key, 0) + 1;
      } else if (name == "gathering.failed") {
        auto key = e.value("reason", "?");
        failReasons[key] = failReasons.value(key, 0) + 1;
        if (e.value("failures", 0) > 0) ++failed;
      } else if (name == "challenge.closed") {
        auto key = e.value("outcome", "?");
        challenges[key] = challenges.value(key, 0) + 1;
      } else if (name == "session.disconnected") {
        auto key = e.value("reason", "?");
        disconnects[key] = disconnects.value(key, 0) + 1;
      } else if (name == "route.session_started") {
        ++sessions;
      } else if (name == "route.mine_gone") {
        auto key = e.value("reason", "?");
        gone[key] = gone.value(key, 0) + 1;
      } else if (name == "map.respawn_observed") {
        auto& r = respawn[e.value("name", "?")];
        if (r.is_null()) r = {{"n", 0}, {"min_s", 1 << 30}, {"max_s", 0}};
        int v = e.value("respawn_s", 0);
        r["n"] = r["n"].get<int>() + 1;
        r["min_s"] = std::min(r["min_s"].get<int>(), v);
        r["max_s"] = std::max(r["max_s"].get<int>(), v);
      } else if (name == "incident.recorded") {
        ++incidents;
      } else if (name == "ai.call") {
        auto& a = aiCalls[e.value("agent", "?")];
        if (a.is_null()) a = {{"calls", 0}, {"failed", 0}, {"input_tokens", 0}, {"output_tokens", 0}, {"cost_usd", 0.0}};
        a["calls"] = a["calls"].get<int>() + 1;
        if (!e.value("ok", false)) a["failed"] = a["failed"].get<int>() + 1;
        a["input_tokens"] = a["input_tokens"].get<std::int64_t>() + e.value("input_tokens", 0);
        a["output_tokens"] = a["output_tokens"].get<std::int64_t>() + e.value("output_tokens", 0);
        a["cost_usd"] = std::round((a["cost_usd"].get<double>() + e.value("cost_usd", 0.0)) * 1e4) / 1e4;
      } else if (name == "tk.cycle_done") {
        ++tkCycles;
        tkSeconds += std::max(0, e.value("duration_s", 0));
        tkExp += std::max(0, e.value("exp_gain", 0));
      } else if (name == "tk.stopped") {
        auto key = e.value("reason", "?");
        tkStops[key] = tkStops.value(key, 0) + 1;
      } else if (name.rfind("nav.", 0) == 0) {
        auto key = name == "nav.stuck" ? "stuck_" + e.value("step", std::string{"?"}) : name.substr(4);
        nav[key] = nav.value(key, 0) + 1;
      }
    }
  }
  return {{"account", c.id},
          {"hours", hours},
          {"from", first},
          {"to", last},
          {"gathered", gathered},
          {"gathered_by_material", byMaterial},
          {"failed", failed},
          {"fail_reasons", failReasons},
          {"per_hour", hours > 0 ? std::round(gathered / hours * 10) / 10 : 0.0},
          {"route_sessions", sessions},
          {"mines_gone", gone},
          {"respawn_by_material", respawn},
          {"challenges", challenges},
          {"ai_calls", aiCalls},
          {"navigation", nav},
          {"tk",
           {{"cycles", tkCycles},
            {"cycles_per_hour", hours > 0 ? std::round(tkCycles / hours * 10) / 10 : 0.0},
            {"exp", tkExp},
            {"exp_per_hour", hours > 0 ? std::round(static_cast<double>(tkExp) / hours) : 0.0},
            {"avg_cycle_s", tkCycles ? tkSeconds / tkCycles : 0},
            {"stops", tkStops}}},
          {"disconnects", disconnects},
          {"incidents", incidents}};
}

json readState(int pid) {
  tcg::platform::ProcMemory mem(pid);
  if (!mem.ok()) return {{"error", "cannot open memory (errno " + std::to_string(mem.error()) + ")"}};
  tcg::game::GameReader r(mem);
  auto host = r.host();
  if (!host) return {{"error", "host not found (not in world, or layout changed)"}};
  json j = {{"position", {host->position.x, host->position.y, host->position.z}}};
  if (auto a = r.action(*host)) j["action"] = {{"kind", static_cast<int>(a->kind)}, {"gather_tid", a->gatherTid}};
  if (auto m = r.mines(*host)) {
    json arr = json::array();
    for (auto& x : *m)
      arr.push_back({{"id", x.id},
                     {"tid", x.tid},
                     {"name", x.info->name},
                     {"category", tcg::game::categoryName(x.info->category)},
                     {"distance_m", tcg::game::distance2d(host->position, x.position)}});
    j["mines"] = arr;
  }
  return j;
}

std::vector<std::byte> load(const fs::path& p) {
  auto s = tcg::platform::readFile(p);
  if (!s) throw std::runtime_error("cannot read " + p.string());
  std::vector<std::byte> b(s->size());
  std::memcpy(b.data(), s->data(), s->size());
  return b;
}

int pckCommand(const Args& a) {
  auto& p = a.positional;
  if (p.size() >= 3 && p[1] == "list") {
    tcg::game::Pck pck(p[2]);
    json arr = json::array();
    for (auto& e : pck.entries()) arr.push_back({{"path", e.path}, {"size", e.size}, {"csize", e.csize}});
    return print(arr);
  }
  if (p.size() == 5 && p[1] == "extract") {
    tcg::game::Pck pck(p[2]);
    auto* e = pck.find(tcg::game::toLower(p[3]));
    if (!e) return print({{"error", "not found: " + p[3]}});
    auto data = pck.read(*e);
    std::ofstream(p[4], std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return print({{"extracted", p[3]}, {"bytes", data.size()}});
  }
  if (p.size() >= 5 && p[1] == "replace") {
    tcg::game::Pck pck(p[2]);
    std::map<std::string, std::vector<std::byte>> files;
    for (std::size_t i = 4; i < p.size(); ++i) {
      auto eq = p[i].find('=');
      if (eq == std::string::npos) return print({{"error", "expected ARCHIVE_PATH=LOCAL_FILE"}});
      files[p[i].substr(0, eq)] = load(p[i].substr(eq + 1));
    }
    pck.replace(p[3], files);
    return print({{"written", p[3]}, {"files", files.size()}});
  }
  return print({{"error", "usage: tcg pck list FILE | extract FILE PATH OUT | replace FILE OUT PATH=LOCAL..."}});
}

}  // namespace

int main(int argc, char** argv) {
  auto a = parse(argc, argv);
  if (a.positional.empty()) {
    std::cerr << "usage: tcg "
                 "status|stats|relog|booth|booth-sell|route-start|route-stop|farm-start|farm-stop|market|quests|quest-start|"
                 "quest-stop|tk-"
                 "start|tk-stop|"
                 "prepare-"
                 "client|read-state|dump|dump-"
                 "info|pck ...\n";
    return 2;
  }
  // Alias: Auto Farm is also "auto-farm-start" / "auto-farm-stop".
  std::string cmd = a.positional[0];
  if (cmd == "auto-farm-start") cmd = "farm-start";
  if (cmd == "auto-farm-stop") cmd = "farm-stop";
  // Alias: Auto Quest is also "missao-automatica-start" / "missao-automatica-stop" (and auto-quest-*).
  if (cmd == "missao-automatica-start" || cmd == "auto-quest-start") cmd = "quest-start";
  if (cmd == "missao-automatica-stop" || cmd == "auto-quest-stop") cmd = "quest-stop";
  try {
    if (cmd == "status") return print(ask(account(a), {{"type", "status"}}));
    if (cmd == "relog") return print(ask(account(a), {{"type", "relog"}}));
    if (cmd == "map-mines") return print(ask(account(a), {{"type", "map.mines"}}));
    if (cmd == "market") {  // tcg market --item 800[,801...] [--buying] [--top N]
      auto acc = account(a);
      json tids = json::array();
      std::string items = a.flag("item", "");
      if (items == "sell")  // the account's [market] sell list
        for (auto t : acc.marketSell) items += (items == "sell" ? "" : ",") + std::to_string(t);
      if (items.rfind("sell", 0) == 0) items = items.substr(4);
      for (std::size_t p = 0; p < items.size();) {
        auto q = items.find(',', p);
        tids.push_back(std::stoul(items.substr(p, q - p)));
        p = q == std::string::npos ? items.size() : q + 1;
      }
      if (tids.empty()) return print({{"error", "usage: tcg market --item TID[,TID...]|sell [--buying] [--top N]"}});
      int mode = a.flags.count("buying") ? 2 : 1;
      auto before = ask(acc, {{"type", "market.results"}});
      auto sent = ask(acc, {{"type", "market.search"}, {"mode", mode}, {"tids", tids}});
      if (!sent.value("sent", false)) return print({{"error", "search not sent (not in world, or no Payload)"}});
      for (int i = 0; i < 40; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        auto r = ask(acc, {{"type", "market.results"}, {"tids", tids}});
        if (r.value("seq", -1) != before.value("seq", -2) && r.value("mode", 0) == mode &&
            (r.value("state", 0) == 2 || r.value("state", 0) == 5)) {
          if (r.value("state", 0) == 5) return print({{"error", "the server refused the search"}});
          auto offers = r["offers"];
          auto top = static_cast<std::size_t>(std::stoul(a.flag("top", "20")));
          if (offers.size() > top) offers.erase(offers.begin() + static_cast<std::ptrdiff_t>(top), offers.end());
          return print({{"mode", mode == 2 ? "buying" : "selling"}, {"offers", offers}});
        }
      }
      return print({{"error", "no reply from the server in 10 s"}});
    }
    if (cmd == "map-request")
      return print(ask(account(a), {{"type", "map.request"},
                                    {"x_min", std::stoi(a.flag("x-min", "1000"))},
                                    {"z_min", std::stoi(a.flag("z-min", "-3500"))},
                                    {"x_max", std::stoi(a.flag("x-max", "3100"))},
                                    {"z_max", std::stoi(a.flag("z-max", "-1400"))}}));
    if (cmd == "hunting-grounds") {
      auto c = account(a);
      auto data = tcg::game::loadMobData(c.original);
      tcg::features::GroundFilter f;
      f.xMin = std::stod(a.flag("x-min", "2000"));
      f.xMax = std::stod(a.flag("x-max", "3100"));
      f.zMin = std::stod(a.flag("z-min", "-3500"));
      f.zMax = std::stod(a.flag("z-max", "-2650"));
      json arr = json::array();
      for (const auto& g : tcg::features::buildHuntingGrounds(data, f)) {
        json pts = json::array();
        for (auto& [x, z] : g.points) pts.push_back({x, z});
        arr.push_back({{"id", g.id},
                       {"tid", g.tid},
                       {"name", g.name},
                       {"level", g.level},
                       {"hp", g.hp},
                       {"exp", g.exp},
                       {"aggressive", g.aggressive},
                       {"elite", g.elite},
                       {"single", g.single},
                       {"x", g.x},
                       {"z", g.z},
                       {"radius", g.radius},
                       {"points", pts}});
      }
      return print({{"monsters", data.monsters.size()}, {"spawns", data.spawns.size()}, {"grounds", arr}});
    }
    if (cmd == "farm-start" || cmd == "farm-stop")
      return print(
          ask(account(a), {{"type", cmd == "farm-start" ? "farm.start" : "farm.stop"}, {"here", a.flags.count("here") > 0}}));
    if (cmd == "payload") {  // tcg payload --cmd "select 0x8010cc6b" (spaces become the verb's tabs)
      auto line = a.flag("cmd", "");
      std::replace(line.begin(), line.end(), ' ', '\t');
      return print(ask(account(a), {{"type", "payload.cmd"}, {"line", line}}));
    }
    if (cmd == "quest-start") return print(ask(account(a), {{"type", "quest.start"}}));
    if (cmd == "tk-start") return print(ask(account(a), {{"type", "tk.start"}}));
    if (cmd == "tk-stop") return print(ask(account(a), {{"type", "tk.stop"}}));
    if (cmd == "quest-stop") return print(ask(account(a), {{"type", "quest.stop"}}));
    if (cmd == "quests") return print(ask(account(a), {{"type", "quest.list"}}));
    if (cmd == "booth") {  // tcg booth --owner ID: open that player's booth, then read it
      auto acc = account(a);
      auto owner = std::stoul(a.flag("owner", "0"), nullptr, 0);
      if (owner) {
        auto sent = ask(acc, {{"type", "booth.open"}, {"owner", owner}});
        if (!sent.value("sent", false)) return print({{"error", "not sent (activity running, or not in world)"}});
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
      }
      return print(ask(acc, {{"type", "booth.read"}}));
    }
    if (cmd == "booth-sell") {  // tcg booth-sell --owner ID [--item TID,...]: sell to that booth's wanted list
      auto acc = account(a);
      auto owner = std::stoul(a.flag("owner", "0"), nullptr, 0);
      if (!owner) return print({{"error", "--owner required"}});
      json tids = json::array();
      std::string items = a.flag("item", "");
      for (std::size_t p = 0; p < items.size();) {
        auto q = items.find(',', p);
        tids.push_back(std::stoul(items.substr(p, q - p)));
        p = q == std::string::npos ? items.size() : q + 1;
      }
      // Once live the server refused a well-formed sale ("Servico nao disponivel"), right after a
      // login; the same packet went through later. So: check the money, reopen and retry once.
      json sale;
      for (int attempt = 1; attempt <= 2; ++attempt) {
        auto sent = ask(acc, {{"type", "booth.open"}, {"owner", owner}});
        if (!sent.value("sent", false)) return print({{"error", "not sent (activity running, or not in world)"}});
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        sale = ask(acc, {{"type", "booth.sell"}, {"tids", tids}});
        if (!sale.value("sent", false)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2000));
        auto after = ask(acc, {{"type", "booth.read"}});
        sale["money_after"] = after.value("money", -1);
        sale["attempt"] = attempt;
        if (sale.value("money_after", -1) > sale.value("money_before", -1)) break;
      }
      return print(sale);
    }
    if (cmd == "peek")
      return print(ask(account(a), {{"type", "mem.read"},
                                    {"addr", std::stoul(a.flag("addr", "0"), nullptr, 0)},
                                    {"len", std::stoul(a.flag("len", "64"), nullptr, 0)}}));
    if (cmd == "move-to")
      return print(
          ask(account(a), {{"type", "move.to"}, {"x", std::stof(a.flag("x", "0"))}, {"z", std::stof(a.flag("z", "0"))}}));
    if (cmd == "route-start") return print(ask(account(a), {{"type", "route.start"}}));
    if (cmd == "route-stop") return print(ask(account(a), {{"type", "route.stop"}}));
    if (cmd == "stats") return print(stats(account(a), std::stod(a.flag("hours", "24"))));
    if (cmd == "prepare-client") {
      auto c = account(a);
      fs::path root = a.flag("root", fs::current_path().string());
      tcg::game::PrepareOptions po{
          c.original, c.copy,           root / "bridge" / "autogather.lua", root / "bridge" / "interfaces" / "autogather.xml",
          {},         c.noTreeCollision};
      if (c.executor == tcg::config::AccountConfig::Executor::Payload) {
        po.payloadDll = root / "build" / "payload" / "version.dll";
        if (!fs::exists(po.payloadDll)) return print({{"error", "build the Payload first: scripts/build-payload"}});
      }
      auto r = tcg::game::prepareClient(po);
      return print({{"copy", c.copy.string()}, {"copied", r.copied}, {"steps", r.steps}});
    }
    if (cmd == "read-state") return print(readState(std::stoi(a.flag("pid", "0"))));
    if (cmd == "dump") {
      auto st = tcg::platform::writeProcessDump(std::stoi(a.flag("pid", "0")), a.flag("out", "memory.tcgdump.zst"));
      return print({{"regions", st.regions},
                    {"raw_bytes", st.rawBytes},
                    {"file_bytes", st.fileBytes},
                    {"unreadable", st.unreadableRegions}});
    }
    if (cmd == "dump-info" && a.positional.size() == 2) {
      auto img = tcg::platform::loadDump(a.positional[1]);
      return print({{"regions", img.regionCount()}, {"bytes", img.totalBytes()}});
    }
    if (cmd == "pck") return pckCommand(a);
  } catch (const std::exception& e) {
    return print({{"error", e.what()}});
  }
  std::cerr << "unknown command: " << cmd << "\n";
  return 2;
}
