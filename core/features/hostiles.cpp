#include "features/hostiles.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
constexpr double kStrikeM = 40;          // farthest a skill reaches, and some
constexpr double kHoldM = 300;           // no Mine this near to where it was seen
constexpr std::int64_t kFreshMs = 1500;  // the HP comes up to a second after the hit
constexpr std::int64_t kHostileMs = 900'000, kForgetMs = 60'000;
constexpr std::int64_t kApartMs = 45'000;  // out of sight this long: the next sight is another meeting
double apart(const platform::Vec3& a, const platform::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
}  // namespace

void Hostiles::observe(const std::vector<game::OtherPlayer>& players, std::uint32_t selfId, std::int64_t nowMs) {
  for (const auto& p : players) {
    auto& t = tracks_[p.id];
    if (nowMs < t.hostileUntilMs && nowMs - t.seenMs > kApartMs) {
      ++t.meetings;
      t.hostileUntilMs = nowMs + kHostileMs;
    }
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
  auto& t = tracks_[by->id];
  if (nowMs >= t.hostileUntilMs) t.meetings = 1;
  t.hostileUntilMs = nowMs + kHostileMs;
  struckMs_ = nowMs;
  return by;
}

std::optional<Hostiles::Near> Hostiles::inView(const platform::Vec3& self, std::int64_t nowMs) const {
  std::optional<Near> near;
  for (const auto& [id, t] : tracks_) {
    if (nowMs >= t.hostileUntilMs || nowMs - t.seenMs > kFreshMs) continue;
    double d = apart(t.at, self);
    if (d <= kHoldM && (!near || d < near->distanceM)) near = Near{id, d};
  }
  return near;
}

bool Hostiles::hunts(std::uint32_t id) const {
  auto it = tracks_.find(id);
  return it != tracks_.end() && it->second.meetings >= 2;
}

std::optional<std::uint32_t> Hostiles::killed(const platform::Vec3& self, std::int64_t nowMs) {
  constexpr std::int64_t kSeenMs = 10'000;
  Track* by = nullptr;
  std::uint32_t who = 0;
  for (auto& [id, t] : tracks_) {
    if (nowMs >= t.hostileUntilMs || nowMs - t.seenMs > kSeenMs || (by && apart(t.at, self) >= apart(by->at, self))) continue;
    by = &t;
    who = id;
  }
  if (!by) return std::nullopt;
  by->meetings = std::max(by->meetings, 2);
  by->hostileUntilMs = nowMs + kHostileMs;
  return who;
}

std::optional<platform::Vec3> Hostiles::lastSeen(std::uint32_t id) const {
  auto it = tracks_.find(id);
  return it == tracks_.end() ? std::nullopt : std::optional(it->second.at);
}

std::optional<Point2> hideout(const std::vector<Point2>& zones, Point2 self, std::optional<Point2> hunter) {
  std::optional<Point2> best;
  double bestM = 0;
  constexpr double kTheirsM = 1e6;
  for (const auto& z : zones) {
    double d = std::hypot(z.x - self.x, z.z - self.z);
    if (hunter && std::hypot(z.x - hunter->x, z.z - hunter->z) <= d) d += kTheirsM;
    if (!best || d < bestM) {
      best = z;
      bestM = d;
    }
  }
  return best;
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
