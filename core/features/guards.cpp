#include "features/guards.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
constexpr double kReachM = 16;   // sees or reaches the Mine from there (sight 11-13 m, 16 for the largest)
constexpr double kThreatM = 25;  // farther than this from the Mine: chasing from the last place
constexpr std::int64_t kFreshMs = 1500, kRecentMs = 5000, kLatelyMs = 60'000;
constexpr std::int64_t kBackHomeMs = 30'000;  // live: home again 15 to 25 s after it began

double fromMine(const platform::Vec3& p, Point2 mine) { return std::hypot(p.x - mine.x, p.z - mine.z); }
}  // namespace

const char* Guards::homeName(Home h) { return h == Home::Near ? "near" : h == Home::Far ? "far" : "unknown"; }

void Guards::observe(const std::vector<game::Monster>& monsters, std::uint32_t selfId, std::int64_t nowMs) {
  for (const auto& m : monsters) {
    auto& t = tracks_[m.id];
    t.tid = m.tid;
    t.at = m.position;
    t.seenMs = nowMs;
    t.attacking = selfId != 0 && m.target == selfId;
    if (t.attacking)
      t.attackMs = nowMs;
    else if (!t.attackMs || nowMs - t.attackMs >= kBackHomeMs)
      t.home = m.position;
  }
  std::erase_if(tracks_, [&](const auto& t) { return nowMs - t.second.seenMs > kLatelyMs; });
}

std::vector<Guards::Attacker> Guards::attackers(Point2 mine, std::int64_t nowMs, std::int64_t withinMs) const {
  std::vector<Attacker> out;
  for (const auto& [id, t] : tracks_) {
    bool now = t.attacking && nowMs - t.seenMs <= kFreshMs;
    bool lately = withinMs > 0 && t.attackMs && nowMs - t.attackMs <= withinMs;
    double d = fromMine(t.at, mine);
    if ((!now && !lately) || d > kThreatM) continue;
    auto home = !t.home ? Home::Unknown : fromMine(*t.home, mine) <= kReachM ? Home::Near : Home::Far;
    out.push_back({t.tid, d, home});
  }
  return out;
}

Guards::Home Guards::home(Point2 mine, std::int64_t nowMs) const {
  auto h = Home::Unknown;
  for (const auto& [id, t] : tracks_) {
    if (!t.attackMs || nowMs - t.attackMs > kRecentMs || !t.home || fromMine(t.at, mine) > kThreatM) continue;
    if (fromMine(*t.home, mine) <= kReachM) return Home::Near;
    h = Home::Far;
  }
  return h;
}

bool Guards::anyAttacks(std::int64_t nowMs, std::int64_t withinMs) const {
  return std::any_of(tracks_.begin(), tracks_.end(),
                     [&](const auto& t) { return t.second.attackMs && nowMs - t.second.attackMs <= withinMs; });
}

std::set<std::uint32_t> Guards::living(Point2 mine) const {
  std::set<std::uint32_t> out;
  for (const auto& [id, t] : tracks_)
    if (t.home && fromMine(*t.home, mine) <= kReachM) out.insert(t.tid);
  return out;
}

bool Guards::standing(Point2 mine, std::int64_t nowMs) const {
  for (const auto& [id, t] : tracks_)
    if (t.attackMs && nowMs - t.attackMs <= kLatelyMs && nowMs - t.seenMs <= kFreshMs && fromMine(t.at, mine) <= kReachM)
      return true;
  return false;
}

}  // namespace tcg::features
