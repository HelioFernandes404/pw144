#pragma once
// Auto Farm's skills: which attack to cast next, and the self-buffs between fights.
#include "features/executor.h"
#include "features/farm/types.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <unordered_map>
#include <vector>

namespace tcg::features {

class Rotation {
 public:
  Rotation(const FarmConfig& config, ActionExecutor& executor, const platform::Clock& clock)
      : c_(config), exec_(executor), clock_(clock) {}

  // Casts the first skill of the Rotation the Client takes; false: none now.
  bool cast(const FarmView& v);
  // Casts a self-buff that is missing, through the tiger form and back for one that needs it; true: busy with it.
  bool buff(const FarmView& v);
  // Casts a shield when the fight goes badly; false: not needed, or none ready.
  bool guard(const FarmView& v, int attackers);

 private:
  // Skills castable now, best first.
  std::vector<int> ready(const FarmView& v) const;
  std::vector<int> comboReady(const FarmView& v) const;
  const game::SkillInfo* info(int skill) const;
  bool affordable(int skill, const FarmView& v) const;

  const FarmConfig& c_;
  ActionExecutor& exec_;
  const platform::Clock& clock_;
  std::int64_t lastCastMs_ = 0, nextCastMs_ = 0;
  bool buffDue(int skill, const FarmView& v, std::int64_t now) const;
  void castBuff(int skill, std::int64_t now);

  std::int64_t buffUntilMs_ = 0;
  std::unordered_map<int, std::int64_t> lastBuffMs_;
  std::unordered_map<int, int> buffTries_;  // in a row without the effect showing
};

}  // namespace tcg::features
