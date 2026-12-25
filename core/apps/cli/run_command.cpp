// tcg run: orders to the quest runner of an Account while it plays (scripts/run_orders.py, docs/protocol/runner.md).
#include "apps/cli/cli.h"
#include "platform/unix_socket.h"

#include <charconv>
#include <set>
#include <stdexcept>

namespace tcg::cli {

using nlohmann::json;

namespace {

constexpr const char* kUsage = "usage: tcg run [status] | why [ID] | pause | resume | skip [ID] | later [ID] | next ID [--alone]";

json order(const config::AccountConfig& c, const json& req) {
  try {
    platform::UnixClient cli(c.runDir / "quest-run.sock");
    cli.send(req.dump());
    auto line = cli.readLine(20000);  // `why` and `next` ask the Daemon first
    if (line.empty()) return {{"error", "no reply from the quest runner"}};
    return json::parse(line);
  } catch (const std::exception& e) {
    return {{"error", std::string("no quest runner to talk to: ") + e.what()}};
  }
}

int questId(const std::string& s) {
  int id = 0;
  auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), id);
  if (bad != std::errc() || end != s.data() + s.size() || id <= 0) throw std::runtime_error("not a quest id: " + s);
  return id;
}

}  // namespace

// An order goes to the partner's runner too, about the same quest: one of a pair left alone would wait for the other.
int runCommand(const Args& a) {
  const auto what = a.positional.size() > 1 ? a.positional[1] : std::string("status");
  static const std::set<std::string> known{"status", "why", "pause", "resume", "skip", "later", "next"};
  const bool hasId = a.positional.size() > 2;
  const bool noId = what == "status" || what == "pause" || what == "resume";
  if (!known.contains(what) || a.positional.size() > 3 || (hasId && noId) || (!hasId && what == "next"))
    throw std::runtime_error(kUsage);
  json req{{"type", "run." + what}};
  if (hasId) req["task"] = questId(a.positional[2]);
  const auto own = account(a);
  if (what == "status" || what == "why") return print(order(own, req));

  const auto now = order(own, {{"type", "run.status"}});
  if (now.contains("error")) return print(now);
  if (!hasId && !noId) {
    if (!now["quest"].is_object()) throw std::runtime_error("no quest under way: say which one");
    req["task"] = now["quest"]["id"];
  }
  json out{{"accounts", {{std::to_string(own.id), order(own, req)}}}};
  if (const int partner = now.value("partner", 0); partner > 0 && !a.flags.contains("alone")) {
    Args other = a;
    other.flags["account"] = std::to_string(partner);
    other.flags.erase("config");
    out["accounts"][std::to_string(partner)] = order(account(other), req);
  }
  for (const auto& [id, reply] : out["accounts"].items())
    if (reply.contains("error")) out["error"] = "account " + id + ": " + reply["error"].get<std::string>();
  return print(out);
}

}  // namespace tcg::cli
