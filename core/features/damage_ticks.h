#pragma once
// Tells a tick of a lasting effect (poison, bleeding) from a hit. A tick takes the same HP again every
// 3 s, wherever the character is (live, 2026-12-23: 168, 168, 167 at 60 m over the monsters); a hit is
// random. The first tick of an effect cannot be told from a hit.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>

namespace tcg::features {

class DamageTicks {
 public:
  // One loss of HP. true: it repeats one of 3 s (or 6 s: one missed) before.
  bool add(int lost, std::int64_t nowMs) {
    while (!seen_.empty() && nowMs - seen_.front().ms > 2 * kPeriodMs + kSlackMs) seen_.pop_front();
    bool tick = std::any_of(seen_.begin(), seen_.end(), [&](const Loss& p) {
      auto gap = nowMs - p.ms;
      bool inStep = std::llabs(gap - kPeriodMs) <= kSlackMs || std::llabs(gap - 2 * kPeriodMs) <= kSlackMs;
      return inStep && std::abs(lost - p.lost) <= std::max(1, p.lost / 100);
    });
    seen_.push_back({nowMs, lost});
    return tick;
  }

  void clear() { seen_.clear(); }

 private:
  struct Loss {
    std::int64_t ms;
    int lost;
  };
  static constexpr std::int64_t kPeriodMs = 3000, kSlackMs = 500;
  std::deque<Loss> seen_;
};

}  // namespace tcg::features
