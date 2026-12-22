#pragma once
// Auto Farm's pickups: listed items dropped near a mob we killed.
#include "features/executor.h"
#include "features/farm/types.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <set>
#include <vector>

namespace tcg::features {

class Looter {
 public:
  Looter(const FarmConfig& config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  void reset();
  void killedAt(const platform::Vec3& p) { killSpots_.push_back({p, clock_.monoMs()}); }
  // Goes for the nearest item worth it; false: none.
  bool start(const FarmView& v);
  // Picking up; true: over (taken, or given up after the timeout: another player's).
  bool tick(const FarmView& v);
  int looted() const { return looted_; }

 private:
  const game::GroundItem* candidate(const FarmView& v) const;

  struct KillSpot {
    platform::Vec3 pos;
    std::int64_t ms;
  };
  const FarmConfig& c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::vector<KillSpot> killSpots_;
  std::set<std::uint32_t> ignored_;
  std::uint32_t id_ = 0, tid_ = 0;
  std::int64_t startMs_ = 0, lastPickupMs_ = 0;
  int looted_ = 0;
};

}  // namespace tcg::features
