#include "features/hostiles.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
constexpr double kStrikeM = 40;               // farthest a skill reaches, and some
constexpr double kCloseM = 50, kHoldM = 300;  // leaves when this close; no Mine this near to where it was seen
constexpr std::int64_t kFreshMs = 1500;       // the HP comes up to a second after the hit
constexpr std::int64_t kHostileMs = 900'000, kForgetMs = 60'000;
double apart(const platform::Vec3& a, const platform::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
}  // namespace

void Hostiles::observe(const std::vector<game::OtherPlayer>& players, std::uint32_t selfId, std::int64_t nowMs) {
  for (const auto& p : players) {
    auto& t = tracks_[p.id];
    t.at = p.position;
    t.seenMs = nowMs;
    if (selfId != 0 && p.target == selfId) t.targetsUsMs = nowMs;
  }
  std::erase_if(tracks_, [&](const auto& t) { return nowMs - t.second.seenMs > kForgetMs && nowMs >= t.second.hostileUntilMs; });
}

std::optional<Hostiles::Near> Hostiles::struck(const platform::Vec3& self, std::int64_t nowMs) {
  std::optional<Near> by;
  for (const auto& [id, t] : tracks_) {
    if (!t.targetsUsMs || nowMs - t.targetsUsMs > kFreshMs) continue;
    double d = apart(t.at, self);
    if (d <= kStrikeM && (!by || d < by->distanceM)) by = Near{id, d};
  }
  if (!by) return by;
  tracks_[by->id].hostileUntilMs = nowMs + kHostileMs;
  struckMs_ = nowMs;
  return by;
}

std::optional<Hostiles::Near> Hostiles::closeTo(const platform::Vec3& self, std::int64_t nowMs) const {
  std::optional<Near> near;
  for (const auto& [id, t] : tracks_) {
    if (nowMs >= t.hostileUntilMs || nowMs - t.seenMs > kFreshMs) continue;
    double d = apart(t.at, self);
    if (d <= kCloseM && (!near || d < near->distanceM)) near = Near{id, d};
  }
  return near;
}

bool Hostiles::holds(Point2 place, std::int64_t nowMs) const {
  return std::any_of(tracks_.begin(), tracks_.end(), [&](const auto& t) {
    return nowMs < t.second.hostileUntilMs && std::hypot(t.second.at.x - place.x, t.second.at.z - place.z) <= kHoldM;
  });
}

int Hostiles::count(std::int64_t nowMs) const {
  return static_cast<int>(
      std::count_if(tracks_.begin(), tracks_.end(), [&](const auto& t) { return nowMs < t.second.hostileUntilMs; }));
}

}  // namespace tcg::features
