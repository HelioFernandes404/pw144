#pragma once
// Watches the character (phase 0.3, detect only): damage, death (revive in town, then relog),
// inventory free slots (low → notice, full → stop the Route). re/notes/host-vitals-inventory.md
#include "features/executor.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <optional>

namespace tcg::features {

struct HostMonitorConfig {
  int lowFree = 2;     // inventory.low at or below
  int resumeFree = 3;  // after full, resume at or above
  std::int64_t damageWindowMs = 5000;
  std::int64_t reviveAfterMs = 5000;
  std::int64_t reviveRetryMs = 30'000;
  int maxRevives = 3;  // then ask for a relog
};

class HostMonitor {
 public:
  HostMonitor(HostMonitorConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);
  void tick(const std::optional<game::Vitals>& vitals, const std::optional<game::InventorySpace>& inventory);

  bool dead() const { return dead_; }
  bool inventoryFull() const { return full_; }
  bool blocksRoute() const { return dead_ || full_; }
  // True once after the revive attempts ran out.
  bool takeRelogRequest();
  nlohmann::json status() const;

 private:
  HostMonitorConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  int lastHp_ = -1;
  int lostInWindow_ = 0;
  std::int64_t windowStartMs_ = 0;
  bool dead_ = false;
  std::int64_t diedMs_ = 0, lastReviveMs_ = 0;
  int revives_ = 0;
  bool relog_ = false;
  bool full_ = false, low_ = false;
};

}  // namespace tcg::features
