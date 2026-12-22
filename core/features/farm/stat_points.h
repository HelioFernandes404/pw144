#pragma once
// Attribute points spent at every level up, by class (FarmConfig::autoPoints).
#include "features/executor.h"
#include "features/farm/types.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

namespace tcg::features {

class StatPoints {
 public:
  StatPoints(const FarmConfig& config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  void spend(const game::Character& me);

 private:
  const FarmConfig& c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::int64_t lastMs_ = 0;
  int tries_ = 0, unspent_ = -1;  // sends for this unspent count
};

}  // namespace tcg::features
