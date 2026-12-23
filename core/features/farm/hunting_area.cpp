#include "features/farm/hunting_area.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

void HuntingArea::moveTo(double x, double z) {
  x_ = x;
  z_ = z;
  avoidTraps();
}

void HuntingArea::addTrap(const platform::Vec3& p) {
  traps_.push_back(p);
  avoidTraps();
}

bool HuntingArea::nearTrap(const platform::Vec3& p) const {
  return std::any_of(traps_.begin(), traps_.end(),
                     [&](const platform::Vec3& t) { return std::hypot(p.x - t.x, p.z - t.z) <= c_.trapRadiusM; });
}

void HuntingArea::avoidTraps() {
  // A ground centred next to a spot that walled the character in leads back into it: move the
  // centre away from each such spot until it is clear.
  // The whole hunting circle stays trapRadiusM clear of the spot, not just its centre.
  double clear = std::max<double>(c_.trapClearM, radiusM_ + c_.trapRadiusM);
  for (const auto& t : traps_) {
    double dx = x_ - t.x, dz = z_ - t.z, d = std::hypot(dx, dz);
    if (d >= clear) continue;
    if (d < 1) dx = 1, dz = 0, d = 1;
    x_ = t.x + dx / d * clear;
    z_ = t.z + dz / d * clear;
  }
}

bool HuntingArea::reachable(const platform::Vec3& here, double x, double z) const {
  return !c_.reachable || c_.reachable(here.x, here.z, static_cast<float>(x), static_cast<float>(z));
}

void HuntingArea::take(const FarmConfig::GroundCandidate& g, int level, double distanceM) {
  radiusM_ = std::max(c_.groundMinRadiusM, g.radius + 15);
  moveTo(g.x, g.z);
  bus_.emit(ev::FarmGroundChanged{level, g.level, g.name, g.x, g.z, radiusM_, distanceM});
}

bool HuntingArea::upgrade(const platform::Vec3& here, int level, int band) {
  if (!c_.autoGround || c_.grounds.empty() || checkedLevel_ == level) return false;
  checkedLevel_ = level;
  // Level of the current ground: the candidate nearest its center.
  const FarmConfig::GroundCandidate* current = nullptr;
  double currentD = 1e18;
  for (const auto& g : c_.grounds)
    if (double d = std::hypot(g.x - x_, g.z - z_); d < currentD) currentD = d, current = &g;
  if (!current || currentD > std::max(current->radius, radiusM_) + 30) return false;  // unknown ground: leave it
  if (level - current->level < c_.groundTooLowBy) return false;
  const FarmConfig::GroundCandidate* best = nullptr;
  double bestScore = 1e18, bestD = 0;
  for (const auto& g : c_.grounds) {
    int rel = g.level - level;
    if (rel < 0 || rel > std::min(2, band) || g.points < c_.groundMinPoints) continue;
    double d = distanceTo(here, g.x, g.z);
    if (d > c_.groundMaxDistM || !reachable(here, g.x, g.z)) continue;
    double score = d + (rel == 1 ? 0 : 150);
    if (score < bestScore) bestScore = score, best = &g, bestD = d;
  }
  if (!best) return false;
  take(*best, level, bestD);
  return true;
}

bool HuntingArea::switchNear(const platform::Vec3& here, int level, double maxM) {
  if (!c_.autoGround) return false;
  int band = std::min(2, c_.maxLevelAbove);
  const FarmConfig::GroundCandidate* best = nullptr;
  double bestD = maxM;
  for (const auto& g : c_.grounds) {
    int rel = g.level - level;
    if (rel < -c_.groundTooLowBy || rel > band || g.points < c_.groundMinPoints) continue;
    if (std::hypot(g.x - x_, g.z - z_) <= radiusM_) continue;  // same ground
    double d = distanceTo(here, g.x, g.z);
    if (d < bestD && reachable(here, g.x, g.z)) bestD = d, best = &g;
  }
  if (!best) return false;
  take(*best, level, bestD);
  return true;
}

void HuntingArea::watchCrowd(const FarmView& v) {
  if (!v.players) return;
  auto now = clock_.monoMs();
  std::map<std::uint32_t, std::int64_t> still;
  playersNear_ = 0;
  for (const auto& p : *v.players) {
    if (!contains(p.position) || isMate(v, p.id)) continue;
    ++playersNear_;
    auto known = crowdSince_.find(p.id);
    auto since = known != crowdSince_.end() ? known->second : now;
    still[p.id] = since;
    if (now - since >= c_.crowdedMs && !crowdReported_[p.id]) {
      crowdReported_[p.id] = true;
      bus_.emit(ev::FarmGroundCrowded{p.id, distance(p.position), (now - since) / 1000});
    }
  }
  crowdSince_ = std::move(still);
}

}  // namespace tcg::features
