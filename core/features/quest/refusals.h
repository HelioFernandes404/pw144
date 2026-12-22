#pragma once
// Tasks left alone for a while after a refusal; repeated ones back off. Kept across Daemon restarts.
#include "platform/clock.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>

namespace tcg::features {

class Refusals {
 public:
  explicit Refusals(const platform::Clock& clock) : clock_(clock) {}

  // Skips the task for baseMs, x2 at each refusal of it (time-of-day or unknown prerequisites), up to 24 h.
  void add(std::uint32_t task, std::int64_t baseMs);
  bool skipped(std::uint32_t task) const;
  // {"task": {"until": wall-clock ms, "refusals": n}}
  nlohmann::json save() const;
  void restore(const nlohmann::json& j);
  nlohmann::json history() const;  // {"task": count}

 private:
  const platform::Clock& clock_;
  std::map<std::uint32_t, std::int64_t> skipUntil_;
  std::map<std::uint32_t, int> count_;
};

}  // namespace tcg::features
