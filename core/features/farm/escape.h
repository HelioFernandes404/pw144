#pragma once
// Stepping out of a spot where every target is unreachable (rocks, a pit): a short walk, a different compass direction each time.
#include "features/executor.h"
#include "features/farm/types.h"
#include "platform/clock.h"

namespace tcg::features {

class Escape {
 public:
  // Trapped: two steps in a row that moved nowhere, no walk gets out.
  enum class Result { None, Walking, Trapped };

  Escape(const FarmConfig& config, ActionExecutor& executor, const platform::Clock& clock)
      : c_(config), exec_(executor), clock_(clock) {}

  void start(const platform::Vec3& here);
  // `interrupted`: a mob is on us, stop walking now.
  Result tick(const platform::Vec3& here, bool interrupted);

 private:
  const FarmConfig& c_;
  ActionExecutor& exec_;
  const platform::Clock& clock_;
  int count_ = 0, failures_ = 0;
  std::int64_t untilMs_ = 0;  // 0: not escaping
  platform::Vec3 from_{};
};

}  // namespace tcg::features
