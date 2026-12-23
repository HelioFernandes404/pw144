#include "features/quest/watch.h"

#include <cstdint>
#include <map>
#include <string>

namespace tcg::features {

using nlohmann::json;

namespace {

constexpr int kStuck = 3;  // recoveries of one trip: past the harmless re-plan and side step

struct Step {
  std::uint32_t task = 0;
  std::string state, reason;
};

std::map<std::uint32_t, Step> steps(const json& s) {
  std::map<std::uint32_t, Step> out;
  for (const auto& t : s.value("tasks", json::array()))
    out[t.value("step", 0U)] = {t.value("task", 0U), t.value("state", ""), t.value("reason", "")};
  return out;
}

bool anyWorking(const std::map<std::uint32_t, Step>& all) {
  for (const auto& [id, s] : all)
    if (s.state == "working") return true;
  return false;
}

bool hasTask(const std::map<std::uint32_t, Step>& all, std::uint32_t task) {
  for (const auto& [id, s] : all)
    if (s.task == task) return true;
  return false;
}

json jobOf(const json& s) { return s.contains("job") && s["job"].is_object() ? s["job"] : json::object(); }

void jobChanges(const json& before, const json& after, json& out) {
  auto b = jobOf(before), a = jobOf(after);
  auto state = a.value("state", "");
  bool same = a.value("id", 0) == b.value("id", 0) && state == b.value("state", "");
  if (!state.empty() && state != "running" && !same) out.push_back({{"what", "job_" + state}, {"job", a.value("id", 0)}});
}

void taskChanges(const json& before, const json& after, json& out) {
  if (!before.contains("tasks") || !after.contains("tasks")) return;  // unreadable: a loading screen
  auto b = steps(before), a = steps(after);
  std::map<std::uint32_t, bool> closed;
  for (const auto& [id, s] : b)
    if (!hasTask(a, s.task)) closed[s.task] = true;
  for (const auto& [task, yes] : closed) out.push_back({{"what", "task_closed"}, {"task", task}});
  for (const auto& [id, s] : a) {
    auto was = b.find(id);
    if (s.state == "working" || s.reason == "searching" ||
        (was != b.end() && was->second.state == s.state && was->second.reason == s.reason))
      continue;
    json e{{"what", "task_" + s.state}, {"task", s.task}, {"step", id}};
    if (!s.reason.empty()) e["reason"] = s.reason;
    out.push_back(std::move(e));
  }
  if (anyWorking(b) && !anyWorking(a)) out.push_back({{"what", "all_done"}});
}

}  // namespace

json questChanges(const json& before, const json& after) {
  json out = json::array();
  jobChanges(before, after, out);
  taskChanges(before, after, out);
  if (int was = before.value("level", 0), now = after.value("level", 0); was > 0 && now > was)
    out.push_back({{"what", "level_up"}, {"level", now}});
  if (!before.value("dead", false) && after.value("dead", false)) out.push_back({{"what", "died"}});
  if (before.value("recoveries", 0) < kStuck && after.value("recoveries", 0) >= kStuck) out.push_back({{"what", "stuck"}});
  return out;
}

bool questBusy(const json& s) {
  auto job = jobOf(s).value("state", "");
  return job == "running" || job == "paused" || s.value("quest_mode", false);
}

}  // namespace tcg::features
