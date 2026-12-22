// tcg stats: aggregates from the event log, no Daemon needed.
#include "apps/cli/cli.h"
#include "platform/files.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace tcg::cli {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
// Counters over the events of one Account.
struct Tally {
  json byMaterial = json::object(), failReasons = json::object(), challenges = json::object(), disconnects = json::object();
  json gone = json::object(), respawn = json::object(), aiCalls = json::object(), nav = json::object();
  int gathered = 0, failed = 0, sessions = 0, incidents = 0;
  int tkCycles = 0, tkSeconds = 0;
  std::int64_t tkExp = 0;
  json tkStops = json::object();
  std::string first, last;

  static void count(json& counts, const std::string& key) { counts[key] = counts.value(key, 0) + 1; }
  void addRespawn(const json& e) {
    auto& r = respawn[e.value("name", "?")];
    if (r.is_null()) r = {{"n", 0}, {"min_s", 1 << 30}, {"max_s", 0}};
    int v = e.value("respawn_s", 0);
    r["n"] = r["n"].get<int>() + 1;
    r["min_s"] = std::min(r["min_s"].get<int>(), v);
    r["max_s"] = std::max(r["max_s"].get<int>(), v);
  }
  void addAiCall(const json& e) {
    auto& a = aiCalls[e.value("agent", "?")];
    if (a.is_null()) a = {{"calls", 0}, {"failed", 0}, {"input_tokens", 0}, {"output_tokens", 0}, {"cost_usd", 0.0}};
    a["calls"] = a["calls"].get<int>() + 1;
    if (!e.value("ok", false)) a["failed"] = a["failed"].get<int>() + 1;
    a["input_tokens"] = a["input_tokens"].get<std::int64_t>() + e.value("input_tokens", 0);
    a["output_tokens"] = a["output_tokens"].get<std::int64_t>() + e.value("output_tokens", 0);
    a["cost_usd"] = std::round((a["cost_usd"].get<double>() + e.value("cost_usd", 0.0)) * 1e4) / 1e4;
  }
  void add(const json& e) {
    last = e.value("ts", "");
    if (first.empty()) first = last;
    auto name = e.value("event", "");
    if (name == "gathering.gathered") {
      ++gathered;
      count(byMaterial, e.value("name", "?"));
    } else if (name == "gathering.failed") {
      count(failReasons, e.value("reason", "?"));
      if (e.value("failures", 0) > 0) ++failed;
    } else if (name == "challenge.closed") {
      count(challenges, e.value("outcome", "?"));
    } else if (name == "session.disconnected") {
      count(disconnects, e.value("reason", "?"));
    } else if (name == "route.session_started") {
      ++sessions;
    } else if (name == "route.mine_gone") {
      count(gone, e.value("reason", "?"));
    } else if (name == "map.respawn_observed") {
      addRespawn(e);
    } else if (name == "incident.recorded") {
      ++incidents;
    } else if (name == "ai.call") {
      addAiCall(e);
    } else if (name == "tk.cycle_done") {
      ++tkCycles;
      tkSeconds += std::max(0, e.value("duration_s", 0));
      tkExp += std::max(0, e.value("exp_gain", 0));
    } else if (name == "tk.stopped") {
      count(tkStops, e.value("reason", "?"));
    } else if (name.rfind("nav.", 0) == 0) {
      count(nav, name == "nav.stuck" ? "stuck_" + e.value("step", std::string{"?"}) : name.substr(4));
    }
  }
  json report(int account, double hours) const {
    return {{"account", account},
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
};

json stats(const tcg::config::AccountConfig& c, double hours) {
  auto cutoff = tcg::platform::isoUtc(tcg::platform::SystemClock().epochMs() - static_cast<std::int64_t>(hours * 3600'000));
  std::vector<fs::path> files;
  std::error_code ec;
  for (auto& f : fs::directory_iterator(c.runDir, ec))
    if (f.path().filename().string().rfind("events-", 0) == 0) files.push_back(f.path());
  std::sort(files.begin(), files.end());
  Tally tally;
  for (auto& f : files) {
    std::ifstream in(f);
    std::string line;
    while (std::getline(in, line)) {
      auto e = json::parse(line, nullptr, false);
      if (e.is_discarded() || e.value("ts", "") < cutoff) continue;
      tally.add(e);
    }
  }
  return tally.report(c.id, hours);
}
}  // namespace

int statsCommand(const Args& a) { return print(stats(account(a), std::stod(a.flag("hours", "24")))); }

}  // namespace tcg::cli
