#pragma once
// Tasks left alone for a while after a refusal; repeated ones back off. Kept across Daemon restarts.
#include "platform/clock.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <string>

namespace tcg::features {

class Refusals {
 public:
  explicit Refusals(const platform::Clock& clock) : clock_(clock) {}

  // Skips the task for baseMs, x2 at each refusal of it (time-of-day or unknown prerequisites), up to 24 h.
  void add(std::uint32_t task, std::int64_t baseMs, const std::string& reason = "");
  void forget(std::uint32_t task) { skipUntil_.erase(task); }
  bool skipped(std::uint32_t task) const;
  std::int64_t leftMs(std::uint32_t task) const;  // of the skip; 0: not skipped
  std::string reason(std::uint32_t task) const;   // of the last refusal; "unknown" when saved without one
  // {"task": {"until": wall-clock ms, "refusals": n, "reason": last one}}
  nlohmann::json save() const;
  void restore(const nlohmann::json& j);
  nlohmann::json history() const;  // {"task": count}

 private:
  const platform::Clock& clock_;
  std::map<std::uint32_t, std::int64_t> skipUntil_;
  std::map<std::uint32_t, int> count_;
  std::map<std::uint32_t, std::string> reason_;
};

}  // namespace tcg::features
