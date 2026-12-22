#include "features/farm/stat_points.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
constexpr int venomancer = 3, mercenary = 5;  // class ids (re/data/skills.jsonl cls)
}  // namespace

void StatPoints::spend(const game::Character& me) {
  if (!c_.autoPoints || me.unspentPoints <= 0) {
    unspent_ = -1;
    return;
  }
  auto now = clock_.monoMs();
  if (me.unspentPoints != unspent_) unspent_ = me.unspentPoints, tries_ = 0;
  if (tries_ > c_.pointsAttempts || (tries_ && now - lastMs_ < c_.pointsRetryMs)) return;
  if (tries_ == c_.pointsAttempts) {  // still unspent after the last send
    ++tries_;
    bus_.emit(ev::FarmPointsFailed{me.level, me.unspentPoints});
    return;
  }
  int target = 0;
  game::PointSplit split;
  if (c_.classId == venomancer) {
    target = std::min(game::strengthTarget(c_.arcaneArmor, me.level, game::armor_essence::venomancer_mask), c_.mageStrCap);
    split = game::mageSplit(me.unspentPoints, me.str, target);
  } else if (c_.classId == mercenary) {
    target = game::strengthTarget(c_.weapons, me.level, c_.classMask);
    split = game::fullDexSplit(me.unspentPoints, me.str, target);
  } else {
    return;  // no rule for this class (or not detected yet)
  }
  if (!exec_.addStatusPoints(0, split.intelligence, split.strength, split.agility)) return;
  lastMs_ = now;
  if (++tries_ == 1) bus_.emit(ev::FarmPointsSpent{me.level, split.strength, split.agility, split.intelligence, target});
}

}  // namespace tcg::features
