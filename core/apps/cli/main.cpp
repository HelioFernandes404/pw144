// tcg: command line for humans and AI agents. Every command prints JSON on stdout.
//   tcg status [--account N]                 live state from the Daemon socket
//   tcg booth [--owner ID]                   open a player booth (owner = market search owner), read it
//   tcg booth-sell --owner ID [--item T,..]  sell our pack to that booth's wanted list
//   tcg booth-buy --owner ID --item T --max P [--count N]   buy there once, never above P a unit
//   tcg refuel [--item T --count N]          the worn flyer's charge; with an item, puts N of those stones in
//   tcg stats [--account N] [--hours H]      aggregates from the event log (no Daemon needed)
//   tcg route-seed [--account N]             Route Memory from the event logs (no Daemon needed)
//   tcg world-obstacles                      buildings and rocks of the map for [world] obstacles
//   tcg itinerary FROM GOAL... [--stones X,Z;X,Z] [--without horse,wings]   seconds of each way there
//   tcg probe X,Y,Z [X,Y,Z ...]              every floor at each point; metres to the first wall from the first
//   tcg relog | route-start | route-stop | farm-start | farm-stop | tk-start | tk-stop [--account N]
//   tcg prepare-client [--account N]         build/refresh the Account's Client copy
//   tcg read-state --pid P                   one memory read (host, action, Mines)
//   tcg dump --pid P --out FILE              full memory dump (zstd)
//   tcg dump-info FILE                       regions of a dump
//   tcg pck list FILE | pck extract FILE PATH OUT | pck replace FILE OUT PATH=LOCAL...
//   tcg quest list | accept ID | deliver ID [--choice N] | do ID | goto ID | only ID,.. | choose ID N
//   tcg go X,Z | go npc ID|NAME [--fly|--walk|--teleport]; tcg job [ID] | watch [--timeout S] | stop
//   tcg char | equip SLOT|ITEM | quest rewards ID | teleport list | teleport to NAME|INDEX [--dry-run]
//   tcg quest suggest [--minutes 60] | quest why ID | mobs [--near M] | kill ID|NAME [--count N]
//   tcg party [state] | invite ID | accept --from ID | leave   accepts only that player's invite
//   tcg skill list [--all] | skill learn ID|NAME | skill learn --all (--dry-run)
//   tcg pet hatch [SLOT|ITEM] [--dry-run]    the egg of the bag, at the nearest pet NPC
//   tcg use SLOT|ITEM | points --int N .. | npc list | npc shop NPC | npc buy NPC --item ITEM [--count N] (--dry-run)
//   tcg know [WORDS...] [--json] | know add BRANCH/FILE/ENTRY --text T --source S ...   knowledge tree, offline
//   tcg run [status] | why [ID] | pause | resume | skip [ID] | later [ID] | next ID [--alone]   the quest runner, while it plays
//   common: --root DIR (repository root, default cwd), --config FILE
#include "apps/cli/cli.h"
#include "platform/unix_socket.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <iostream>
#include <set>

namespace fs = std::filesystem;
using nlohmann::json;

namespace tcg::cli {

tcg::config::AccountConfig account(const Args& a) {
  fs::path root = a.flag("root", fs::current_path().string());
  fs::path file = a.flag("config");
  if (file.empty()) file = root / "config" / "accounts" / (tcg::config::accountNamed(a.flag("account", "1"), root) + ".toml");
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

namespace {

Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    std::string s = argv[i];
    if (s.rfind("--", 0) == 0) {
      std::string k = s.substr(2);
      static const std::set<std::string> alone{"fly",     "walk", "teleport", "clear",
                                               "dry-run", "all",  "json",     "alone"};  // never take a value
      if (!alone.contains(k) && i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0)
        a.flags[k] = argv[++i];
      else
        a.flags[k] = "1";
    } else {
      a.positional.push_back(s);
    }
  }
  return a;
}

using Request = std::function<json(const Args&)>;
using Handler = std::function<int(const Args&)>;

json payloadRequest(const Args& a) {  // tcg payload --cmd "select 0x8010cc6b" (spaces become the verb's tabs)
  auto line = a.flag("cmd", "");
  std::replace(line.begin(), line.end(), ' ', '\t');
  return {{"type", "payload.cmd"}, {"line", line}};
}

json mapRequest(const Args& a) {
  return {{"type", "map.request"},
          {"x_min", std::stoi(a.flag("x-min", "1000"))},
          {"z_min", std::stoi(a.flag("z-min", "-3500"))},
          {"x_max", std::stoi(a.flag("x-max", "3100"))},
          {"z_max", std::stoi(a.flag("z-max", "-1400"))}};
}

json peekRequest(const Args& a) {
  return {{"type", "mem.read"},
          {"addr", std::stoul(a.flag("addr", "0"), nullptr, 0)},
          {"len", std::stoul(a.flag("len", "64"), nullptr, 0)}};
}

// tcg party [state] | invite ID | accept --from ID | leave
json partyRequest(const Args& a) {
  const auto what = a.positional.size() > 1 ? a.positional[1] : std::string("state");
  auto id = [](const std::string& s) { return static_cast<std::uint32_t>(std::stoul(s, nullptr, 0)); };
  if (what == "state") return {{"type", "party.state"}};
  if (what == "leave") return {{"type", "party.leave"}};
  if (what == "invite" && a.positional.size() > 2) return {{"type", "party.invite"}, {"id", id(a.positional[2])}};
  if (what == "accept" && a.flags.contains("from")) return {{"type", "party.accept"}, {"from", id(a.flag("from"))}};
  throw std::runtime_error("usage: tcg party [state] | invite ID | accept --from ID | leave");
}

// Commands that are one request to the Daemon, whose answer is printed.
const std::map<std::string, Request>& requests() {
  auto plain = [](const char* type) { return [type](const Args&) { return json{{"type", type}}; }; };
  auto farm = [](const char* type) {
    return [type](const Args& a) { return json{{"type", type}, {"here", a.flags.count("here") > 0}}; };
  };
  static const std::map<std::string, Request> table{
      {"status", plain("status")},
      {"relog", plain("relog")},
      {"map-mines", plain("map.mines")},
      {"map-request", mapRequest},
      {"farm-start", farm("farm.start")},
      {"farm-stop", farm("farm.stop")},
      {"quest-start", plain("quest.start")},
      {"quest-stop", plain("quest.stop")},
      {"quests", plain("quest.list")},
      {"stop", plain("job.stop")},
      {"char", plain("char.state")},
      {"tk-start", plain("tk.start")},
      {"tk-stop", plain("tk.stop")},
      {"route-start", plain("route.start")},
      {"route-stop", plain("route.stop")},
      {"party", partyRequest},
      {"payload", payloadRequest},
      {"peek", peekRequest},
      {"move-to",
       [](const Args& a) {
         return json{{"type", "move.to"}, {"x", std::stof(a.flag("x", "0"))}, {"z", std::stof(a.flag("z", "0"))}};
       }},
  };
  return table;
}

// Commands with a flow of their own.
const std::map<std::string, Handler>& handlers() {
  static const std::map<std::string, Handler> table{
      {"stats", statsCommand},
      {"route-seed", routeSeedCommand},
      {"world-obstacles", worldObstaclesCommand},
      {"probe", probeCommand},
      {"itinerary", itineraryCommand},
      {"market", marketCommand},
      {"booth", boothCommand},
      {"booth-sell", boothSellCommand},
      {"booth-buy", boothBuyCommand},
      {"refuel", refuelCommand},
      {"hunting-grounds", huntingGroundsCommand},
      {"prepare-client", prepareClientCommand},
      {"read-state", readStateCommand},
      {"dump", dumpCommand},
      {"dump-info", dumpInfoCommand},
      {"pck", pckCommand},
      {"quest", questCommand},
      {"go", goCommand},
      {"job", jobCommand},
      {"teleport", teleportCommand},
      {"equip", itemCommand},
      {"use", itemCommand},
      {"points", pointsCommand},
      {"npc", npcCommand},
      {"skill", skillCommand},
      {"pet", petCommand},
      {"mobs", mobsCommand},
      {"kill", killCommand},
      {"watch", watchCommand},
      {"know", knowCommand},
      {"run", runCommand},
  };
  return table;
}

std::string canonical(const std::string& cmd) {
  static const std::map<std::string, std::string> aliases{
      {"auto-farm-start", "farm-start"},          {"auto-farm-stop", "farm-stop"},
      {"auto-quest-start", "quest-start"},        {"auto-quest-stop", "quest-stop"},
      {"missao-automatica-start", "quest-start"}, {"missao-automatica-stop", "quest-stop"},
      {"mineracao-start", "route-start"},         {"mineracao-stop", "route-stop"},
  };
  auto it = aliases.find(cmd);
  return it == aliases.end() ? cmd : it->second;
}

int usage() {
  std::string names;
  for (const auto& [name, r] : requests()) names += name + "|";
  for (const auto& [name, h] : handlers()) names += name + "|";
  names.pop_back();
  std::cerr << "usage: tcg " << names << " ...\n";
  return 2;
}

int run(int argc, char** argv) {
  auto a = parse(argc, argv);
  if (a.positional.empty()) return usage();
  auto cmd = canonical(a.positional[0]);
  try {
    if (auto r = requests().find(cmd); r != requests().end()) return print(ask(account(a), r->second(a)));
    if (auto h = handlers().find(cmd); h != handlers().end()) return h->second(a);
  } catch (const std::exception& e) {
    return print({{"error", e.what()}});
  }
  std::cerr << "unknown command: " << cmd << "\n";
  return 2;
}

}  // namespace
}  // namespace tcg::cli

int main(int argc, char** argv) { return tcg::cli::run(argc, argv); }
