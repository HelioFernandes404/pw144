// tcg quest <verb>, tcg go, job, stop, watch: playing the character by command (docs/protocol/socket.md, Jobs).
#include "apps/cli/cli.h"
#include "features/quest/watch.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace tcg::cli {

using nlohmann::json;

namespace {

unsigned number(const std::string& s, const char* what) {
  std::size_t used = 0;
  unsigned long v = 0;
  try {
    v = std::stoul(s, &used);
  } catch (const std::exception&) {
    used = 0;
  }
  if (used == 0 || used != s.size()) throw std::runtime_error(std::string(what) + " must be a number");
  return static_cast<unsigned>(v);
}

unsigned task(const Args& a) {
  if (a.positional.size() < 3) throw std::runtime_error("which Task? give its id");
  return number(a.positional[2], "the Task");
}

// The words from `from` on as one name, or a number.
json nameOrId(const Args& a, std::size_t from) {
  std::string name;
  for (std::size_t i = from; i < a.positional.size(); ++i) name += (name.empty() ? "" : " ") + a.positional[i];
  if (name.empty()) throw std::runtime_error("a name or a number is missing");
  bool id = name.find_first_not_of("0123456789") == std::string::npos;
  return id ? json(number(name, "the id")) : json(name);
}

json withFlags(const Args& a, json req) {
  for (const char* f : {"fly", "walk", "teleport"})
    if (a.flags.contains(f)) req[f] = true;
  if (a.flags.contains("dry-run")) req["dry_run"] = true;
  if (a.flags.contains("choice")) req["choice"] = number(a.flag("choice"), "--choice");
  return req;
}

json errand(const Args& a) { return withFlags(a, {{"type", "job.start"}, {"kind", a.positional[1]}, {"task", task(a)}}); }

json event(const Args& a) {
  json req{{"type", "job.start"}, {"kind", "event"}, {"task", task(a)}, {"cycles", number(a.flag("cycles", "0"), "--cycles")}};
  if (auto at = a.flag("at", ""); !at.empty()) req["at"] = json::parse("[" + at + "]");
  if (auto pick = a.flag("pick", ""); !pick.empty()) req["pick"] = pick;
  return req;
}

json suggest(const Args& a) {
  json req{{"type", "quest.suggest"}};
  for (const auto& [flag, key] :
       {std::pair{"minutes", "minutes"}, std::pair{"range", "range"}, std::pair{"speed", "speed"}, std::pair{"kill-s", "kill_s"}})
    if (a.flags.contains(flag)) req[key] = std::stod(a.flag(flag));
  return req;
}

json only(const Args& a) {
  json ids = json::array();
  if (!a.flags.contains("clear")) {
    if (a.positional.size() < 3) throw std::runtime_error("quest only ID[,ID] | quest only --clear");
    const auto& list = a.positional[2];
    for (std::size_t i = 0; i <= list.size();) {
      auto end = std::min(list.find(',', i), list.size());
      ids.push_back(number(list.substr(i, end - i), "each Task"));
      i = end + 1;
    }
  }
  return {{"type", "quest.only"}, {"tasks", ids}};
}

json choose(const Args& a) {
  if (a.positional.size() < 4) throw std::runtime_error("quest choose TASK N (0-based, as quest list shows)");
  return {{"type", "quest.choose"}, {"task", task(a)}, {"choice", number(a.positional[3], "the choice")}};
}

using Verb = json (*)(const Args&);
const std::map<std::string, Verb>& verbs() {
  static const std::map<std::string, Verb> table{
      {"list", [](const Args&) { return json{{"type", "quest.state"}}; }},
      {"accept", errand},
      {"deliver", errand},
      {"do", errand},
      {"event", event},
      {"goto", [](const Args& a) { return withFlags(a, {{"type", "job.start"}, {"kind", "go"}, {"task", task(a)}}); }},
      {"rewards", [](const Args& a) { return json{{"type", "quest.rewards"}, {"task", task(a)}}; }},
      {"why", [](const Args& a) { return json{{"type", "quest.why"}, {"task", task(a)}}; }},
      {"suggest", suggest},
      {"only", only},
      {"choose", choose},
      {"start", [](const Args&) { return json{{"type", "quest.start"}}; }},
      {"stop", [](const Args&) { return json{{"type", "quest.stop"}}; }},
  };
  return table;
}

}  // namespace

int questCommand(const Args& a) {
  auto verb = a.positional.size() > 1 ? a.positional[1] : "";
  if (verb == "watch") return watchCommand(a);
  auto it = verbs().find(verb);
  if (it == verbs().end()) {
    std::string names;
    for (const auto& [name, v] : verbs()) names += name + "|";
    std::cerr << "usage: tcg quest " << names << "watch ...\n";
    return 2;
  }
  return print(ask(account(a), it->second(a)));
}

int goCommand(const Args& a) {
  json req{{"type", "job.start"}, {"kind", "go"}};
  const auto& p = a.positional;
  if (p.size() >= 3 && p[1] == "npc") {
    req["npc"] = nameOrId(a, 2);
  } else if (auto comma = p.size() == 2 ? p[1].find(',') : std::string::npos; comma != std::string::npos) {
    req["x"] = (std::stof(p[1].substr(0, comma)) - 400) * 10;  // map coordinates
    req["z"] = (std::stof(p[1].substr(comma + 1)) - 550) * 10;
  } else {
    throw std::runtime_error("go X,Z (map coordinates) | go npc ID|NAME");
  }
  return print(ask(account(a), withFlags(a, req)));
}

int teleportCommand(const Args& a) {
  auto verb = a.positional.size() > 1 ? a.positional[1] : "";
  if (verb == "list") return print(ask(account(a), {{"type", "teleport.list"}}));
  if (verb != "to") throw std::runtime_error("teleport list | teleport to NAME|INDEX [--dry-run]");
  return print(ask(account(a), withFlags(a, {{"type", "job.start"}, {"kind", "teleport"}, {"to", nameOrId(a, 2)}})));
}

// A number below 256 is a bag slot, any other an item id.
int itemCommand(const Args& a) {  // equip, use
  json req{{"type", "job.start"}, {"kind", a.positional[0]}};
  auto what = nameOrId(a, 1);
  req[what.is_number() && what < 256 ? "slot" : "item"] = what;
  return print(ask(account(a), withFlags(a, req)));
}

int pointsCommand(const Args& a) {
  json req{{"type", "job.start"}, {"kind", "points"}};
  for (const char* k : {"str", "agi", "int", "vit"})
    if (a.flags.contains(k)) req[k] = number(a.flag(k), k);
  return print(ask(account(a), withFlags(a, req)));
}

int skillCommand(const Args& a) {
  auto verb = a.positional.size() > 1 ? a.positional[1] : "";
  bool all = a.flags.contains("all");
  if (verb == "list") return print(ask(account(a), {{"type", "skill.list"}, {"all", all}}));
  if (verb != "learn" || (!all && a.positional.size() < 3))
    throw std::runtime_error("skill list [--all] | skill learn ID|NAME [--dry-run] | skill learn --all [--dry-run]");
  json req{{"type", "job.start"}, {"kind", "learn"}};
  all ? req["all"] = true : req["skill"] = nameOrId(a, 2);
  return print(ask(account(a), withFlags(a, req)));
}

int petCommand(const Args& a) {
  if (a.positional.size() < 2 || a.positional[1] != "hatch") throw std::runtime_error("pet hatch [SLOT|ITEM] [--dry-run]");
  json req{{"type", "job.start"}, {"kind", "hatch"}};
  if (a.positional.size() > 2) {
    auto what = nameOrId(a, 2);
    req[what.is_number() && what < 256 ? "slot" : "item"] = what;
  }
  return print(ask(account(a), withFlags(a, req)));
}

int npcCommand(const Args& a) {
  auto verb = a.positional.size() > 1 ? a.positional[1] : "";
  if (verb == "list") return print(ask(account(a), {{"type", "npc.list"}}));
  if (verb == "shop") return print(ask(account(a), {{"type", "npc.shop"}, {"npc", nameOrId(a, 2)}}));
  if (verb != "buy" || !a.flags.contains("item"))
    throw std::runtime_error("npc list | npc shop ID|NAME | npc buy ID|NAME --item ID|NAME [--count N] [--dry-run]");
  auto item = a.flag("item");
  bool id = !item.empty() && item.find_first_not_of("0123456789") == std::string::npos;
  json req{
      {"type", "job.start"}, {"kind", "buy"}, {"npc", nameOrId(a, 2)}, {"item", id ? json(number(item, "--item")) : json(item)}};
  req["count"] = number(a.flag("count", "1"), "--count");
  return print(ask(account(a), withFlags(a, req)));
}

int mobsCommand(const Args& a) {
  return print(ask(account(a), {{"type", "mobs.list"}, {"near", std::stod(a.flag("near", "100"))}}));
}

int killCommand(const Args& a) {
  json req{
      {"type", "job.start"}, {"kind", "kill"}, {"monster", nameOrId(a, 1)}, {"count", number(a.flag("count", "1"), "--count")}};
  return print(ask(account(a), withFlags(a, req)));
}

int jobCommand(const Args& a) {
  return print(
      ask(account(a), {{"type", "job.status"}, {"id", a.positional.size() > 1 ? number(a.positional[1], "the job") : 0}}));
}

int watchCommand(const Args& a) {
  auto acc = account(a);
  auto until = std::chrono::steady_clock::now() + std::chrono::seconds(std::stoi(a.flag("timeout", "50")));
  auto before = ask(acc, {{"type", "quest.state"}});
  if (before.contains("error")) return print(before);
  auto now = before;
  json changes = json::array();
  while (features::questBusy(before) && changes.empty() && std::chrono::steady_clock::now() < until) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    auto next = ask(acc, {{"type", "quest.state"}});
    if (next.contains("error")) continue;  // a loading screen, a relog
    changes = features::questChanges(before, next);
    now = std::move(next);
  }
  return print({{"changes", changes}, {"busy", features::questBusy(now)}, {"state", now}});
}

}  // namespace tcg::cli
