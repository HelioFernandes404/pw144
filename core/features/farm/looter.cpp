#include "features/farm/looter.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

void Looter::reset() {
  killSpots_.clear();
  ignored_.clear();
  looted_ = 0;
}

const game::GroundItem* Looter::candidate(const FarmView& v) const {
  if (!v.groundItems || !v.host || killSpots_.empty()) return nullptr;
  auto now = clock_.monoMs();
  const game::GroundItem* best = nullptr;
  double bestD = 1e9;
  for (const auto& it : *v.groundItems) {
    if (std::find(c_.lootTids.begin(), c_.lootTids.end(), it.tid) == c_.lootTids.end() || ignored_.contains(it.id)) continue;
    bool nearKill = std::any_of(killSpots_.begin(), killSpots_.end(), [&](const KillSpot& k) {
      return now - k.ms <= c_.lootWindowMs && game::distance2d(k.pos, it.position) <= c_.lootRadiusM;
    });
    if (!nearKill) continue;
    double d = game::distance2d(it.position, v.host->position);
    if (d < bestD) best = &it, bestD = d;
  }
  return best;
}

bool Looter::start(const FarmView& v) {
  const auto* item = candidate(v);
  if (!item) return false;
  id_ = item->id;
  tid_ = item->tid;
  startMs_ = lastPickupMs_ = clock_.monoMs();
  exec_.pickup(id_);
  return true;
}

bool Looter::tick(const FarmView& v) {
  if (!v.groundItems) return false;
  auto now = clock_.monoMs();
  bool present = std::any_of(v.groundItems->begin(), v.groundItems->end(), [&](const auto& g) { return g.id == id_; });
  if (!present) {
    ++looted_;
    bus_.emit(ev::FarmLooted{id_, tid_, now - startMs_});
    return true;
  }
  if (now - startMs_ > c_.lootTimeoutMs) {
    ignored_.insert(id_);
    bus_.emit(ev::FarmLootSkipped{id_, tid_, "timeout"});
    return true;
  }
  bool idle = v.action && v.action->kind == game::ActionKind::Idle;
  if (idle && now - lastPickupMs_ >= c_.pickupReissueMs) {
    lastPickupMs_ = now;
    exec_.pickup(id_);
  }
  return false;
}

}  // namespace tcg::features
