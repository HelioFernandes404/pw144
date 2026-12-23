#include "features/quest/refusals.h"

#include <algorithm>
#include <string>

namespace tcg::features {

void Refusals::add(std::uint32_t task, std::int64_t baseMs, const std::string& reason) {
  reason_[task] = reason;
  int n = std::min(++count_[task], 5);
  skipUntil_[task] = clock_.monoMs() + std::min<std::int64_t>(baseMs << (n - 1), 24 * 3600'000LL);
}

bool Refusals::skipped(std::uint32_t task) const { return leftMs(task) > 0; }

std::int64_t Refusals::leftMs(std::uint32_t task) const {
  auto it = skipUntil_.find(task);
  return it == skipUntil_.end() ? 0 : std::max<std::int64_t>(it->second - clock_.monoMs(), 0);
}

std::string Refusals::reason(std::uint32_t task) const {
  auto it = reason_.find(task);
  return it == reason_.end() || it->second.empty() ? "unknown" : it->second;
}

nlohmann::json Refusals::save() const {
  nlohmann::json j = nlohmann::json::object();
  auto mono = clock_.monoMs(), wall = clock_.epochMs();
  for (const auto& [task, until] : skipUntil_)
    if (until > mono || count_.contains(task)) {  // refusal counts outlive the skip (backoff)
      auto n = count_.find(task);
      j[std::to_string(task)] = {{"until", wall + (until - mono)}, {"refusals", n == count_.end() ? 0 : n->second}};
      if (auto r = reason_.find(task); r != reason_.end() && !r->second.empty()) j[std::to_string(task)]["reason"] = r->second;
    }
  return j;
}

void Refusals::restore(const nlohmann::json& j) {
  if (!j.is_object()) return;
  auto mono = clock_.monoMs(), wall = clock_.epochMs();
  for (const auto& [k, v] : j.items()) {
    auto task = static_cast<std::uint32_t>(std::stoul(k));
    auto until = v.is_object() ? v.value("until", std::int64_t{0}) : v.is_number_integer() ? v.get<std::int64_t>() : 0;
    if (v.is_object()) count_[task] = v.value("refusals", 0), reason_[task] = v.value("reason", std::string{});
    if (until > wall) skipUntil_[task] = mono + (until - wall);
  }
}

nlohmann::json Refusals::history() const {
  nlohmann::json j = nlohmann::json::object();
  for (const auto& [task, n] : count_) j[std::to_string(task)] = n;
  return j;
}

}  // namespace tcg::features
