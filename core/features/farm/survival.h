#pragma once
// Auto Farm staying alive: potions, meditation, and running away when both are out.
#include "features/executor.h"
#include "features/farm/types.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

namespace tcg::features {

class Survival {
 public:
  Survival(const FarmConfig& config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  // HP potion below potionHpPct; MP potion too while `fighting`.
  void drink(const FarmView& v, bool fighting);

  bool needsRest(const game::Vitals& vit) const;
  void startRest(const game::Vitals& vit);
  // Meditates; true: over (recovered, or attacked).
  bool rest(const game::Vitals& vit, bool attacked, bool amulet = false);

  // HP critical, `attackers` mobs on us and no HP potion.
  bool mustFlee(const FarmView& v, int attackers) const;
  // Away from the mobs at `from` (from the ground's centre when on top of them).
  void startFlee(const FarmView& v, int attackers, const platform::Vec3& from, const platform::Vec3& groundCentre);
  // Runs; true: over (safe, or fleeMaxMs passed).
  bool flee(const game::Vitals& vit, int attackers);

 private:
  void drinkHp(const FarmView& v);
  void drinkMp(const FarmView& v);

  const FarmConfig& c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::int64_t lastHpPotionMs_ = -1'000'000, lastMpPotionMs_ = 0;
  bool outOfPotions_ = false;
  std::int64_t restStartMs_ = 0, lastSitMs_ = 0;
  std::int64_t fleeStartMs_ = 0, lastMoveMs_ = 0;
  platform::Vec3 fleeDest_{};
};

}  // namespace tcg::features
