#include "features/farm/survival.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
// The first potion of `tids` (preference order) in the pack.
const game::InventoryItem* findPotion(const std::vector<std::uint32_t>& tids, const std::vector<game::InventoryItem>& items) {
  for (auto tid : tids)
    for (const auto& it : items)
      if (it.tid == tid) return &it;
  return nullptr;
}
}  // namespace

void Survival::drink(const FarmView& v, bool fighting) {
  drinkHp(v);
  if (fighting) drinkMp(v);
}

void Survival::drinkHp(const FarmView& v) {
  if (!v.vitals || !v.items) return;
  const auto& vit = *v.vitals;
  auto now = clock_.monoMs();
  if (vit.maxHp <= 0 || vit.hp * 100.0 >= c_.potionHpPct * vit.maxHp || now - lastHpPotionMs_ < c_.potionGapMs) return;
  if (const auto* potion = findPotion(c_.hpPotions, *v.items)) {
    if (!exec_.useItem(potion->slot)) return;
    outOfPotions_ = false;
    bus_.emit(ev::FarmPotionUsed{potion->tid, vit.hp, vit.maxHp, potion->count - 1});
  } else {
    if (!outOfPotions_) bus_.emit(ev::FarmOutOfPotions{vit.hp, vit.maxHp});  // once; meditation covers it
    outOfPotions_ = true;
  }
  lastHpPotionMs_ = now;
}

void Survival::drinkMp(const FarmView& v) {
  if (!v.vitals || !v.items) return;
  const auto& vit = *v.vitals;
  auto now = clock_.monoMs();
  if (c_.mpPotionPct <= 0 || vit.maxMp <= 0 || vit.mp * 100.0 >= c_.mpPotionPct * vit.maxMp) return;
  if (now - lastMpPotionMs_ < c_.potionGapMs) return;
  for (auto tid : c_.mpPotions)
    for (const auto& it : *v.items)
      if (it.tid == tid && exec_.useItem(it.slot)) {
        lastMpPotionMs_ = now;
        return;
      }
}

bool Survival::needsRest(const game::Vitals& vit) const {
  return (c_.restHpPct > 0 && vit.hp * 100.0 <= c_.restHpPct * vit.maxHp) ||
         (c_.restMpPct > 0 && vit.maxMp > 0 && vit.mp * 100.0 < c_.restMpPct * vit.maxMp);
}

void Survival::startRest(const game::Vitals& vit) {
  restStartMs_ = clock_.monoMs();
  lastSitMs_ = restStartMs_ - c_.sitRetryMs;  // sit on the next tick
  bus_.emit(ev::FarmRestStarted{vit.hp, vit.mp});
}

bool Survival::rest(const game::Vitals& vit, bool attacked, bool amulet) {
  auto now = clock_.monoMs();
  bool recovered = amulet || (vit.hp * 100.0 >= c_.restUntilPct * vit.maxHp &&
                              (c_.restMpPct <= 0 || vit.mp * 100.0 >= c_.restUntilPct * vit.maxMp));
  if (attacked || recovered) {
    bus_.emit(ev::FarmRestEnded{vit.hp, vit.mp, now - restStartMs_, attacked ? "attacked" : "recovered"});
    if (vit.sitting && !attacked) exec_.sit(false);  // the attack stands up by itself
    return true;
  }
  if (!vit.sitting && now - lastSitMs_ >= c_.sitRetryMs) {  // the server refuses right after a fight
    lastSitMs_ = now;
    exec_.sit(true);
  }
  return false;
}

bool Survival::mustFlee(const FarmView& v, int attackers) const {
  if (!v.vitals || attackers <= 0) return false;
  const auto& vit = *v.vitals;
  if (vit.maxHp <= 0 || vit.hp * 100.0 > c_.fleeHpPct * vit.maxHp) return false;
  return !v.items || !findPotion(c_.hpPotions, *v.items);
}

void Survival::startFlee(const FarmView& v, int attackers, const platform::Vec3& from, const platform::Vec3& groundCentre) {
  if (!v.host || !v.vitals) return;
  const auto& me = v.host->position;
  double dx = me.x - from.x, dz = me.z - from.z;
  double len = std::hypot(dx, dz);
  if (len < 0.5) {  // on top of them: run away from the ground center instead
    dx = me.x - groundCentre.x;
    dz = me.z - groundCentre.z;
    len = std::hypot(dx, dz);
    if (len < 0.5) dx = 1, dz = 0, len = 1;
  }
  fleeDest_ = {static_cast<float>(me.x + dx / len * c_.fleeDistM), me.y, static_cast<float>(me.z + dz / len * c_.fleeDistM)};
  fleeStartMs_ = lastMoveMs_ = clock_.monoMs();
  bus_.emit(ev::FarmFleeStarted{v.vitals->hp, v.vitals->maxHp, attackers});
  if (v.vitals->sitting) exec_.sit(false);
  exec_.moveTo(fleeDest_);
}

bool Survival::flee(const game::Vitals& vit, int attackers) {
  auto now = clock_.monoMs();
  bool safe = attackers == 0;
  if (safe || now - fleeStartMs_ > c_.fleeMaxMs) {
    bus_.emit(ev::FarmFleeEnded{vit.hp, now - fleeStartMs_, safe ? "safe" : "timeout"});
    return true;
  }
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    lastMoveMs_ = now;
    exec_.moveTo(fleeDest_);
  }
  return false;
}

}  // namespace tcg::features
