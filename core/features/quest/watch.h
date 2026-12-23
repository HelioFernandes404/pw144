#pragma once
// What changed between two answers to `quest.state` that is worth waking someone for (tcg watch).
#include <nlohmann/json.hpp>

namespace tcg::features {

// [{"what": "job_done" | "job_failed" | "job_cancelled" | "job_paused" | "task_closed" | "task_ready" |
// "task_blocked" | "all_done" | "level_up" | "died" | "stuck", ...}]; empty: nothing.
nlohmann::json questChanges(const nlohmann::json& before, const nlohmann::json& after);
// Whether anything is running that could still change.
bool questBusy(const nlohmann::json& state);

}  // namespace tcg::features
