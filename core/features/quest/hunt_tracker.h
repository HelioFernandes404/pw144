#pragma once
// The kill task Auto Farm works on for Auto Quest: which spawn to hunt at, when to try the next
// one, and when to give the task up.
#include "features/quest/config.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace tcg::features {

class HuntTracker {
 public:
  // None: no spawn within reach. Stalled / Unreachable: give the task up for a while.
  enum class Result { None, Hunting, Stalled, Unreachable };
  // Nearest spawn of a monster, away from the tried ones.
  using Nearest = std::function<std::optional<QuestPoint>(std::uint32_t tid, const std::vector<QuestPoint>& tried)>;

  HuntTracker(const QuestConfig& config, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), bus_(bus), clock_(clock) {}

  const std::optional<HuntRequest>& request() const { return hunt_; }
  void reset() { hunt_.reset(); }
  // Hunts the kill task `q` (worth `exp`) this tick.
  Result update(const game::ActiveQuest& q, const QuestView& v, int exp, const Nearest& nearest);

 private:
  // The spawn to hunt `h.tids` at from `here`; same: go on with the current one unless it has no luck.
  std::optional<QuestPoint> spawn(const HuntRequest& h, const platform::Vec3& here, bool& same, const Nearest& nearest);
  Result watch(const HuntRequest& h, const platform::Vec3& here, int progress, int exp);

  const QuestConfig& c_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::optional<HuntRequest> hunt_;
  int progress_ = -1;
  std::int64_t progressMs_ = 0, startMs_ = 0;
  bool arrived_ = false;
  std::int64_t groundMs_ = -1;     // at this spawn since (or last progress there); -1: on the way
  std::vector<QuestPoint> tried_;  // spawns without luck since the last progress
};

}  // namespace tcg::features
